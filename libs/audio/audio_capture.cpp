// Copyright (c) 2026 rtc-rk-win contributors.
/** @file audio_capture.cpp
 *  @brief Qualified ALSA S32 stereo input and miniaudio S16 mono conversion.
 */
#include "rtc_client/media/audio_capture.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>
#include <utility>
#include "miniaudio.h"
namespace rtc_client::media {
class AudioCapture::Impl final {
 public:
  Impl(CaptureCallback callback, void* context)
      : callback_(callback), context_(context) {}
  ~Impl() {
    if (device_initialized_)
      ma_device_uninit(&device_);
    if (converter_initialized_)
      ma_data_converter_uninit(&converter_, nullptr);
    if (context_initialized_)
      ma_context_uninit(&ma_context_);
  }
  CaptureError Initialize(const std::string& identity) {
    if (!callback_ || identity.size() < 4 ||
        identity.size() >= sizeof(id_.alsa) || identity.rfind("hw:", 0) != 0 ||
        identity.find('\0') != std::string::npos)
      return CaptureError::kInvalidArgument;
    const ma_backend backend = ma_backend_alsa;
    if (ma_context_init(&backend, 1, nullptr, &ma_context_) != MA_SUCCESS)
      return CaptureError::kDevice;
    context_initialized_ = true;
    std::memcpy(id_.alsa, identity.c_str(), identity.size() + 1);
    auto conversion = ma_data_converter_config_init(
        ma_format_s32, ma_format_s16, 2, 1, 48000, 48000);
    if (ma_data_converter_init(&conversion, nullptr, &converter_) != MA_SUCCESS)
      return CaptureError::kConversion;
    converter_initialized_ = true;
    auto config = ma_device_config_init(ma_device_type_capture);
    config.capture.pDeviceID = &id_;
    config.capture.format = ma_format_s32;
    config.capture.channels = 2;
    config.sampleRate = 48000;
    config.periodSizeInFrames = 480;
    config.alsa.noMMap = MA_TRUE;
    config.alsa.noAutoFormat = MA_TRUE;
    config.alsa.noAutoChannels = MA_TRUE;
    config.alsa.noAutoResample = MA_TRUE;
    config.dataCallback = Data;
    config.pUserData = this;
    if (ma_device_init(&ma_context_, &config, &device_) != MA_SUCCESS)
      return CaptureError::kDevice;
    device_initialized_ = true;
    // A successful device init may have selected a fallback native format.
    // This board must never silently return to the known silent S16 path.
    if (device_.capture.internalFormat != ma_format_s32 ||
        device_.capture.internalChannels != 2 || device_.sampleRate != 48000 ||
        device_.capture.internalSampleRate != 48000)
      return CaptureError::kFormat;
    return CaptureError::kNone;
  }
  bool Start() {
    if (error_.load() != CaptureError::kNone)
      return false;
    if (ma_device_start(&device_) != MA_SUCCESS) {
      error_.store(CaptureError::kDevice);
      return false;
    }
    return true;
  }
  void Stop() {
    if (device_initialized_)
      ma_device_stop(&device_);
  }
  CaptureSnapshot snapshot() const {
    CaptureSnapshot value;
    value.error = error_.load();
    value.running = device_initialized_ && ma_device_is_started(&device_);
    value.configured = device_initialized_;
    // Single writer; all counters and the sequence use SC atomics. Bounded
    // retries avoid blocking a snapshot reader behind a preempted audio thread.
    for (int attempt = 0; attempt < 8; ++attempt) {
      const auto before = sequence_.load();
      if (before & 1)
        continue;
      const auto blocks = blocks_.load();
      const auto nonzero = nonzero_.load();
      const auto peak = peak_.load();
      if (before != sequence_.load())
        continue;
      value.blocks = blocks;
      value.samples = blocks * 480;
      value.nonzero_samples = nonzero;
      value.peak = peak;
      value.counters_available = true;
      break;
    }
    return value;
  }

 private:
  static void Data(ma_device* device, void*, const void* input,
                   ma_uint32 frames) {
    auto& self = *static_cast<Impl*>(device->pUserData);
    if (self.error_.load() != CaptureError::kNone)
      return;
    if (!input || frames != 480) {
      self.error_.store(CaptureError::kFormat);
      return;
    }
    std::array<std::int16_t, 480> output{};
    ma_uint64 in_frames = frames, out_frames = output.size();
    if (ma_data_converter_process_pcm_frames(&self.converter_, input,
                                             &in_frames, output.data(),
                                             &out_frames) != MA_SUCCESS ||
        in_frames != frames || out_frames != output.size()) {
      self.error_.store(CaptureError::kConversion);
      return;
    }
    std::uint32_t peak = 0;
    std::uint64_t nonzero = 0;
    for (const auto sample : output) {
      const auto magnitude = static_cast<std::uint32_t>(
          sample < 0 ? -static_cast<int>(sample) : sample);
      peak = std::max(peak, magnitude);
      nonzero += sample != 0;
    }
    self.sequence_.fetch_add(1);
    auto previous = self.peak_.load();
    while (previous < peak &&
           !self.peak_.compare_exchange_weak(previous, peak)) {
    }
    self.blocks_.fetch_add(1);

    self.nonzero_.fetch_add(nonzero);
    self.sequence_.fetch_add(1);
    self.callback_(self.context_, output.data(), output.size());
  }
  const CaptureCallback callback_;
  void* const context_;
  ma_context ma_context_{};
  ma_device device_{};
  ma_device_id id_{};
  ma_data_converter converter_{};
  bool context_initialized_ = false, device_initialized_ = false,
       converter_initialized_ = false;
  std::atomic<CaptureError> error_{CaptureError::kNone};
  std::atomic<std::uint64_t> sequence_{0}, blocks_{0}, nonzero_{0};
  std::atomic<std::uint32_t> peak_{0};
};
AudioCapture::AudioCapture(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
AudioCapture::~AudioCapture() = default;
std::unique_ptr<AudioCapture> AudioCapture::Create(const std::string& identity,
                                                   CaptureCallback callback,
                                                   void* context,
                                                   CaptureError* error) {
  if (!error)
    return nullptr;
  auto impl = std::make_unique<Impl>(callback, context);
  *error = impl->Initialize(identity);
  return *error == CaptureError::kNone
             ? std::unique_ptr<AudioCapture>(new AudioCapture(std::move(impl)))
             : nullptr;
}
bool AudioCapture::Start() {
  return impl_->Start();
}
void AudioCapture::Stop() {
  impl_->Stop();
}
CaptureSnapshot AudioCapture::snapshot() const {
  return impl_->snapshot();
}
}  // namespace rtc_client::media
