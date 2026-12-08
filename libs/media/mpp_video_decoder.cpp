// Copyright (c) 2026 rtc-rk-win contributors.
/** @file mpp_video_decoder.cpp
 *  @brief Bounded decode worker, H.264 negotiation and native DMA-BUF frames.
 */
#include "mpp_video_decoder.h"
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <future>
#include <map>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#if defined(RTC_VIDEO_STARTUP_TRACE)
#include "rtc_client/logging/video_startup.h"
#endif
#include "api/make_ref_counted.h"
#include "api/video/encoded_image.h"
#include "api/video/video_frame.h"
#include "api/video_codecs/video_decoder.h"
#include "modules/video_coding/include/video_error_codes.h"
#include "rtc_base/time_utils.h"
#include "rtc_client/video/h264_access_unit.h"
#include "rtc_client/video/mpp_h264_decoder.h"
namespace rtc_client::media {
namespace {
struct NativeRegistry {
  std::mutex mutex;
  std::map<const webrtc::VideoFrameBuffer*, std::weak_ptr<const DecodedFrame>>
      frames;
};
NativeRegistry& Registry() {
  static NativeRegistry registry;
  return registry;
}
// Non-final because make_ref_counted supplies the SDK refcounting subclass.
class NativeBuffer : public webrtc::VideoFrameBuffer {
 public:
  explicit NativeBuffer(std::shared_ptr<const DecodedFrame> frame)
      : frame_(std::move(frame)) {
    auto& registry = Registry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    if (registry.frames.size() >= 128) {
      throw std::runtime_error("Native frame capacity");
    }
    registry.frames.emplace(this, frame_);
  }
  ~NativeBuffer() override {
    auto& registry = Registry();
    std::lock_guard<std::mutex> lock(registry.mutex);
    registry.frames.erase(this);
  }
  Type type() const override { return Type::kNative; }
  int width() const override {
    return static_cast<int>(frame_->description().width);
  }
  int height() const override {
    return static_cast<int>(frame_->description().height);
  }
  webrtc::scoped_refptr<webrtc::I420BufferInterface> ToI420() override {
    return nullptr;
  }

 private:
  const std::shared_ptr<const DecodedFrame> frame_;
};
std::vector<webrtc::SdpVideoFormat> Formats() {
  std::vector<webrtc::SdpVideoFormat> result;
  for (const auto* profile : {"42e028", "420028"}) {
    for (const auto* mode : {"1", "0"}) {
      result.emplace_back("H264", webrtc::SdpVideoFormat::Parameters{
                                      {"profile-level-id", profile},
                                      {"packetization-mode", mode},
                                      {"level-asymmetry-allowed", "1"}});
    }
  }
  return result;
}
bool Supported(const webrtc::SdpVideoFormat& format) {
  for (const auto& supported : Formats()) {
    if (supported.IsSameCodec(format)) {
      return true;
    }
  }
  return false;
}
class Decoder final : public webrtc::VideoDecoder {
 public:
  Decoder(std::shared_ptr<VideoBudget> budget,
          std::shared_ptr<MppDecoderDiagnostics> diagnostics,
          std::shared_ptr<VideoDecodeGate> gate)
      : budget_(std::move(budget)),
        diagnostics_(std::move(diagnostics)),
        gate_(std::move(gate)),
        lease_(gate_->Register()) {}
  ~Decoder() override { Release(); }
  bool Configure(const Settings& settings) override {
    Release();
    diagnostics_->configured.fetch_add(1);
    if (settings.codec_type() != webrtc::kVideoCodecH264) {
      return false;
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = false;
      need_keyframe_ = true;
    }
    fault_.store(false);
    std::promise<bool> ready;
    auto initialized = ready.get_future();
    try {
      worker_ = std::thread([this, ready = std::move(ready)]() mutable {
        Run(std::move(ready));
      });
    } catch (const std::exception&) {
      return false;
    }
    try {
      if (!initialized.get()) {
        Release();
        return false;
      }
    } catch (const std::exception&) {
      Release();
      return false;
    }
    running_.store(true);
    return true;
  }
  int32_t RegisterDecodeCompleteCallback(
      webrtc::DecodedImageCallback* callback) override {
    std::lock_guard<std::mutex> lock(callback_mutex_);
    callback_ = callback;
    return WEBRTC_VIDEO_CODEC_OK;
  }
  int32_t Decode(const webrtc::EncodedImage& input, int64_t) override {
    diagnostics_->inputs.fetch_add(1);
    std::uint32_t source = 0;
    for (const auto& packet : input.PacketInfos()) {
      if (source != 0 && source != packet.ssrc()) {
        return WEBRTC_VIDEO_CODEC_ERR_PARAMETER;
      }
      source = packet.ssrc();
    }
    if (!gate_->Route(lease_, source)) {
#if defined(RTC_VIDEO_STARTUP_TRACE)
      if (!gate_blocked_.exchange(true)) {
        logging::EmitVideoStage(logging::VideoStage::kDecodeBlocked, 0, 0, 0,
                                {}, source, input.RtpTimestamp());
      }
#endif
      // No frame was queued. Reporting success makes the receive stream clear
      // its keyframe requirement while this decoder still needs a fresh IDR.
      return WEBRTC_VIDEO_CODEC_NO_OUTPUT;
    }
#if defined(RTC_VIDEO_STARTUP_TRACE)
    if (gate_blocked_.exchange(false)) {
      logging::EmitVideoStage(logging::VideoStage::kDecodeResumed, 0, 0, 0, {},
                              source, input.RtpTimestamp());
    }
#endif
    if (fault_.load()) {
      return WEBRTC_VIDEO_CODEC_ERROR;
    }
    if (!running_.load()) {
      return WEBRTC_VIDEO_CODEC_UNINITIALIZED;
    }
    if (!input.data() || input.size() == 0 ||
        input.size() > kMaxH264AccessUnitBytes) {
      return WEBRTC_VIDEO_CODEC_ERR_PARAMETER;
    }
    const std::string_view bytes(reinterpret_cast<const char*>(input.data()),
                                 input.size());
    const auto inspected = InspectH264AccessUnit(bytes);
    if (inspected.error != H264InputError::kNone) {
      diagnostics_->code.store(100 + static_cast<int>(inspected.error));
      return WEBRTC_VIDEO_CODEC_ERR_PARAMETER;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopping_) {
      return WEBRTC_VIDEO_CODEC_UNINITIALIZED;
    }
    if (need_keyframe_ && !inspected.has_idr) {
      return WEBRTC_VIDEO_CODEC_ERROR;
    }
    if (queue_.size() >= 4 || input.size() > 8 * 1024 * 1024 - queued_bytes_) {
      need_keyframe_ = true;
      return WEBRTC_VIDEO_CODEC_ERROR;
    }
    const auto queued_at = std::chrono::steady_clock::now();
    bool trace = false;
#if defined(RTC_VIDEO_STARTUP_TRACE)
    trace =
        inspected.has_idr && queued_at - last_trace_ >= std::chrono::seconds(1);
#endif
    try {
      queue_.push_back(
          {std::string(bytes), input.RtpTimestamp(), queued_at, source, trace});
    } catch (const std::exception&) {
      return WEBRTC_VIDEO_CODEC_MEMORY;
    }
    queued_bytes_ += input.size();
#if defined(RTC_VIDEO_STARTUP_TRACE)
    if (trace) {
      last_trace_ = queued_at;
      logging::EmitVideoStage(logging::VideoStage::kDecodeInput, 0, 0, 0, {},
                              source, input.RtpTimestamp());
    }
#endif
    if (inspected.has_idr) {
      need_keyframe_ = false;
    }
    condition_.notify_one();
    return WEBRTC_VIDEO_CODEC_OK;
  }
  int32_t Release() override {
    running_.store(false);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      stopping_ = true;
    }
    condition_.notify_all();
    if (worker_.joinable()) {
      if (worker_.get_id() == std::this_thread::get_id()) {
        return WEBRTC_VIDEO_CODEC_ERROR;
      }
      worker_.join();
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      queue_.clear();
      queued_bytes_ = 0;
    }
    return WEBRTC_VIDEO_CODEC_OK;
  }
  DecoderInfo GetDecoderInfo() const override {
    DecoderInfo info;
    info.implementation_name = "RK MPP H264";
    info.is_hardware_accelerated = true;
    return info;
  }

 private:
  struct Packet {
    std::string bytes;
    std::uint32_t timestamp;
    std::chrono::steady_clock::time_point queued_at;
    std::uint32_t source = 0;
    bool trace = false;
  };
  void Run(std::promise<bool> ready) noexcept {
    bool acknowledged = false;
    try {
      struct Drain {
        std::shared_ptr<VideoDecodeGate::Lease> lease;
        ~Drain() {
          if (lease) {
            lease->drained.store(true);
          }
        }
      } drain{lease_};
      if (!lease_) {
        ready.set_value(false);
        return;
      }
      static std::atomic<std::uint64_t> generation{1};
      std::unique_ptr<MppH264Decoder> decoder;
      ready.set_value(true);
      acknowledged = true;
      std::optional<Packet> pending;
#if defined(RTC_VIDEO_STARTUP_TRACE)
      struct TraceFrame {
        std::uint32_t timestamp = 0, source = 0;
        bool active = false;
      };
      std::array<TraceFrame, 8> traces{};
      std::size_t next_trace = 0;
#endif
      for (;;) {
        if (!gate_->Allowed(lease_)) {
          pending.reset();
#if defined(RTC_VIDEO_STARTUP_TRACE)
          traces = {};
          next_trace = 0;
#endif
          {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.clear();
            queued_bytes_ = 0;
            need_keyframe_ = true;
          }
          lease_->stage.store(5);
          decoder.reset();
          lease_->stage.store(0);
          lease_->drained.store(true);
        }
        {
          std::unique_lock<std::mutex> lock(mutex_);
          if (!pending && queue_.empty() && !stopping_) {
            condition_.wait_for(lock, std::chrono::milliseconds(2));
          }
          if (stopping_) {
            break;
          }
          if (!pending && !queue_.empty() && gate_->Allowed(lease_)) {
            pending = std::move(queue_.front());
            queue_.pop_front();
          }
        }
        if (!decoder) {
          if (!pending || !gate_->Enter(lease_)) {
            continue;
          }
          MppDecodeStatus error;
          lease_->stage.store(1);
          decoder =
              MppH264Decoder::Open(budget_, generation.fetch_add(1), &error);
          if (!decoder) {
            diagnostics_->code.store(static_cast<int>(error));
            throw std::runtime_error("MPP open failed");
          }
        }
        if (pending) {
          if (std::chrono::steady_clock::now() - pending->queued_at >
              std::chrono::milliseconds(500)) {
            throw std::runtime_error("MPP input deadline");
          }
          lease_->stage.store(2);
          const auto submitted =
              decoder->Put(pending->bytes, pending->timestamp);
          if (submitted == MppDecodeStatus::kOk) {
#if defined(RTC_VIDEO_STARTUP_TRACE)
            if (pending->trace) {
              traces[next_trace++ % traces.size()] = {pending->timestamp,
                                                      pending->source, true};
            }
#endif
            std::lock_guard<std::mutex> lock(mutex_);
            queued_bytes_ -= pending->bytes.size();
            pending.reset();
          } else if (submitted != MppDecodeStatus::kPending) {
            diagnostics_->code.store(static_cast<int>(submitted));
            diagnostics_->native_code.store(decoder->native_error());
            throw std::runtime_error("MPP input failed");
          }
        }
        for (int count = 0; count < 16; ++count) {
          lease_->stage.store(3);
          auto output = decoder->Take();
          if (output.status != MppDecodeStatus::kOk &&
              output.status != MppDecodeStatus::kPending) {
            diagnostics_->code.store(static_cast<int>(output.status));
            diagnostics_->native_code.store(decoder->native_error());
            throw std::runtime_error("MPP output failed");
          }
          if (!output.frame) {
            break;
          }
          diagnostics_->outputs.fetch_add(1);
          const auto timestamp = output.frame->description().rtp_timestamp;
#if defined(RTC_VIDEO_STARTUP_TRACE)
          for (auto& trace_frame : traces) {
            if (trace_frame.active && trace_frame.timestamp == timestamp) {
              logging::EmitVideoStage(logging::VideoStage::kDecodeOutput, 0, 0,
                                      0, {}, trace_frame.source, timestamp);
              trace_frame.active = false;
              break;
            }
          }
#endif
          auto buffer =
              webrtc::make_ref_counted<NativeBuffer>(std::move(output.frame));
          auto frame = webrtc::VideoFrame::Builder()
                           .set_video_frame_buffer(buffer)
                           .set_rtp_timestamp(timestamp)
                           .set_timestamp_us(webrtc::TimeMicros())
                           .build();
          std::lock_guard<std::mutex> lock(callback_mutex_);
          if (callback_) {
            lease_->stage.store(4);
            callback_->Decoded(frame);
          }
        }
        if (pending) {
          std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
      }
    } catch (...) {
      diagnostics_->faults.fetch_add(1);
      fault_.store(true);
      if (!acknowledged) {
        try {
          ready.set_value(false);
        } catch (...) {
        }
      }
    }
  }
  const std::shared_ptr<VideoBudget> budget_;
  const std::shared_ptr<MppDecoderDiagnostics> diagnostics_;
  const std::shared_ptr<VideoDecodeGate> gate_;
  const std::shared_ptr<VideoDecodeGate::Lease> lease_;
  std::thread worker_;
  std::atomic<bool> running_{false}, fault_{false};
  std::mutex mutex_, callback_mutex_;
  std::condition_variable condition_;
  std::deque<Packet> queue_;
  std::size_t queued_bytes_ = 0;
#if defined(RTC_VIDEO_STARTUP_TRACE)
  std::atomic<bool> gate_blocked_{false};
#endif
  bool stopping_ = true, need_keyframe_ = true;
#if defined(RTC_VIDEO_STARTUP_TRACE)
  std::chrono::steady_clock::time_point last_trace_{};  // Protected by mutex_.
#endif
  webrtc::DecodedImageCallback* callback_ = nullptr;
};
class Factory final : public webrtc::VideoDecoderFactory {
 public:
  Factory(std::shared_ptr<VideoBudget> budget,
          std::shared_ptr<MppDecoderDiagnostics> diagnostics,
          std::shared_ptr<VideoDecodeGate> gate)
      : budget_(std::move(budget)),
        diagnostics_(std::move(diagnostics)),
        gate_(std::move(gate)) {}
  std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override {
    return Formats();
  }
  CodecSupport QueryCodecSupport(const webrtc::SdpVideoFormat& format,
                                 bool reference_scaling) const override {
    return {!reference_scaling && Supported(format),
            !reference_scaling && Supported(format)};
  }
  std::unique_ptr<webrtc::VideoDecoder> Create(
      const webrtc::Environment&,
      const webrtc::SdpVideoFormat& format) override {
    diagnostics_->created.fetch_add(1);
    if (!Supported(format)) {
      diagnostics_->code.store(200);
      return nullptr;
    }
    return std::make_unique<Decoder>(budget_, diagnostics_, gate_);
  }

 private:
  const std::shared_ptr<VideoBudget> budget_;
  const std::shared_ptr<MppDecoderDiagnostics> diagnostics_;
  const std::shared_ptr<VideoDecodeGate> gate_;
};
}  // namespace
std::unique_ptr<webrtc::VideoDecoderFactory> CreateMppVideoDecoderFactory(
    std::shared_ptr<VideoBudget> budget,
    std::shared_ptr<MppDecoderDiagnostics> diagnostics,
    std::shared_ptr<VideoDecodeGate> gate) {
  if (!gate) {
    gate = std::make_shared<VideoDecodeGate>();
  }
  if (!diagnostics)
    diagnostics = std::make_shared<MppDecoderDiagnostics>();
  return budget
             ? std::make_unique<Factory>(
                   std::move(budget), std::move(diagnostics), std::move(gate))
             : nullptr;
}
std::shared_ptr<const DecodedFrame> MppFrameFromBuffer(
    const webrtc::VideoFrameBuffer* buffer) {
  auto& registry = Registry();
  std::lock_guard<std::mutex> lock(registry.mutex);
  const auto found = registry.frames.find(buffer);
  return found == registry.frames.end() ? nullptr : found->second.lock();
}
}  // namespace rtc_client::media
