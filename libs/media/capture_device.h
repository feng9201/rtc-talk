// Copyright (c) 2026 rtc-rk-win contributors.
/** @file capture_device.h
 *  @brief WebRTC input bridge using qualified miniaudio S32 hardware capture.
 */
#ifndef RTC_RK_CLIENT_MEDIA_CAPTURE_DEVICE_H_
#define RTC_RK_CLIENT_MEDIA_CAPTURE_DEVICE_H_
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include "output_only_device.h"
#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/media/audio_capture.h"
namespace rtc_client::media {
/** Owner/worker thread lifecycle, except Feed on the capture thread. Playback
 * remains on the original ADM. No capture or mixer operation reaches that ADM.
 */
class CaptureDevice : public OutputOnlyDevice {
 public:
  CaptureDevice(webrtc::scoped_refptr<webrtc::AudioDeviceModule> output,
                std::uint16_t output_index, unsigned output_channels,
                std::string output_identity, std::string input_identity,
                std::shared_ptr<MicrophoneGate> gate);
  ~CaptureDevice() override;
  int32_t Init() override;
  int32_t Terminate() override;
  int32_t RegisterAudioCallback(webrtc::AudioTransport* transport) override;
  int16_t RecordingDevices() override { return 1; }
  int32_t RecordingDeviceName(uint16_t index,
                              char name[webrtc::kAdmMaxDeviceNameSize],
                              char guid[webrtc::kAdmMaxGuidSize]) override;
  int32_t SetRecordingDevice(uint16_t index) override {
    return index == 0 ? 0 : -1;
  }
  int32_t RecordingIsAvailable(bool* available) override;
  int32_t InitRecording() override;
  bool RecordingIsInitialized() const override { return initialized_; }
  int32_t StartRecording() override;
  int32_t StopRecording() override;
  bool Recording() const override;
  int32_t InitMicrophone() override { return InitRecording(); }
  bool MicrophoneIsInitialized() const override { return initialized_; }
  int32_t StereoRecordingIsAvailable(bool* available) const override;
  int32_t SetStereoRecording(bool enabled) override { return enabled ? -1 : 0; }
  int32_t StereoRecording(bool* enabled) const override;
  CaptureSnapshot capture_snapshot() const;

 private:
  static void Feed(void* context, const std::int16_t* pcm,
                   std::size_t frames) noexcept;
  const std::string identity_;
  const std::shared_ptr<MicrophoneGate> gate_;
  std::unique_ptr<AudioCapture> capture_;
  webrtc::AudioTransport* transport_ = nullptr;
  CaptureError first_error_ = CaptureError::kNone;
  bool initialized_ = false;
  std::atomic<bool> callback_failed_{false};
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_CAPTURE_DEVICE_H_
