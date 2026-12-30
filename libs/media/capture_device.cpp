// Copyright (c) 2026 rtc-rk-win contributors.
/** @file capture_device.cpp
 *  @brief Single selected S32 source feeding 10ms mono PCM to AudioTransport.
 */
#include "capture_device.h"
#include <array>
#include <cstring>
#include <utility>
namespace rtc_client::media {
CaptureDevice::CaptureDevice(
    webrtc::scoped_refptr<webrtc::AudioDeviceModule> output,
    std::uint16_t index, unsigned channels, std::string output_identity,
    std::string input_identity, std::shared_ptr<MicrophoneGate> gate)
    : OutputOnlyDevice(std::move(output), index, channels,
                       std::move(output_identity)),
      identity_(std::move(input_identity)),
      gate_(std::move(gate)) {}
CaptureDevice::~CaptureDevice() {
  StopRecording();
}
int32_t CaptureDevice::Init() {
  if (!gate_ || OutputOnlyDevice::Init() != 0)
    return -1;
  // Input is optional. Do not fail the output ADM on a capture-only fault.
  InitRecording();
  return 0;
}
int32_t CaptureDevice::Terminate() {
  StopRecording();
  capture_.reset();
  initialized_ = false;
  transport_ = nullptr;
  return OutputOnlyDevice::Terminate();
}
int32_t CaptureDevice::RegisterAudioCallback(
    webrtc::AudioTransport* transport) {
  const bool resume = Recording();
  StopRecording();  // Quiesce before changing callback ownership.
  if (OutputOnlyDevice::RegisterAudioCallback(transport) != 0)
    return -1;
  transport_ = transport;
  if (resume && transport)
    StartRecording();
  return 0;
}
int32_t CaptureDevice::RecordingDeviceName(uint16_t index, char* name,
                                           char* guid) {
  if (index != 0 || !name || !guid ||
      identity_.size() >= webrtc::kAdmMaxDeviceNameSize ||
      identity_.size() >= webrtc::kAdmMaxGuidSize)
    return -1;
  std::strcpy(name, identity_.c_str());
  std::strcpy(guid, identity_.c_str());
  return 0;
}
int32_t CaptureDevice::RecordingIsAvailable(bool* available) {
  if (!available)
    return -1;
  *available = capture_ != nullptr;
  return 0;
}
int32_t CaptureDevice::InitRecording() {
  if (first_error_ != CaptureError::kNone || callback_failed_.load())
    return -1;
  if (capture_)
    return 0;
  CaptureError error{};
  capture_ = AudioCapture::Create(identity_, Feed, this, &error);
  initialized_ = capture_ != nullptr;
  if (!initialized_) {
    first_error_ = error == CaptureError::kNone ? CaptureError::kDevice : error;
    gate_->Close();
  }
  return initialized_ ? 0 : -1;
}
int32_t CaptureDevice::StartRecording() {
  if (transport_ && capture_ &&
      capture_snapshot().error == CaptureError::kNone &&
      (Recording() || capture_->Start()))
    return 0;
  if (first_error_ == CaptureError::kNone) {
    first_error_ = capture_snapshot().error;
    if (first_error_ == CaptureError::kNone)
      first_error_ = CaptureError::kDevice;
  }
  StopRecording();
  return -1;
}
int32_t CaptureDevice::StopRecording() {
  if (gate_)
    gate_->Close();
  if (capture_)
    capture_->Stop();
  return 0;
}
bool CaptureDevice::Recording() const {
  return capture_ && capture_->snapshot().running;
}
int32_t CaptureDevice::StereoRecordingIsAvailable(bool* available) const {
  if (!available)
    return -1;
  *available = false;
  return 0;
}
int32_t CaptureDevice::StereoRecording(bool* enabled) const {
  if (!enabled)
    return -1;
  *enabled = false;
  return 0;
}
CaptureSnapshot CaptureDevice::capture_snapshot() const {
  auto status = capture_ ? capture_->snapshot() : CaptureSnapshot{};
  if (first_error_ != CaptureError::kNone)
    status.error = first_error_;
  else if (status.error == CaptureError::kNone && callback_failed_.load())
    status.error = CaptureError::kDevice;
  return status;
}
void CaptureDevice::Feed(void* context, const std::int16_t* pcm,
                         std::size_t frames) noexcept {
  auto& self = *static_cast<CaptureDevice*>(context);
  if (self.callback_failed_.load())
    return;
  if (!self.transport_ || frames != 480) {
    self.callback_failed_.store(true);
    self.gate_->Close();
    return;
  }
  std::array<std::int16_t, 480> silence{};
  const auto* samples = self.gate_->is_open() ? pcm : silence.data();
  std::uint32_t ignored_level = 0;
  try {
    if (self.transport_->RecordedDataIsAvailable(
            samples, frames, sizeof(std::int16_t), 1, 48000, 10, 0, 0, false,
            ignored_level) != 0)
      self.callback_failed_.store(true);
  } catch (...) {
    self.callback_failed_.store(true);
  }
  if (self.callback_failed_.load())
    self.gate_->Close();
}
}  // namespace rtc_client::media
