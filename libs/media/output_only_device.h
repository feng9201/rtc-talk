// Copyright (c) 2026 rtc-rk-win contributors.
/** @file output_only_device.h
 *  @brief Private SDK adapter that cannot forward recording or mixer writes.
 */
#ifndef RTC_RK_CLIENT_LIBS_MEDIA_OUTPUT_ONLY_DEVICE_H_
#define RTC_RK_CLIENT_LIBS_MEDIA_OUTPUT_ONLY_DEVICE_H_

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include "api/audio/audio_device.h"
#include "api/scoped_refptr.h"
#include "modules/audio_device/include/audio_device_default.h"

namespace rtc_client::media {

/** Not final: the SDK's make_ref_counted derives its reference counter here.
 * The only exposed device index is 0, mapped to one exact real output device.
 * No recording or mixer-write method ever reaches the underlying ADM.
 */
class OutputOnlyDevice : public webrtc::webrtc_impl::AudioDeviceModuleDefault<
                             webrtc::AudioDeviceModule> {
 public:
  OutputOnlyDevice(webrtc::scoped_refptr<webrtc::AudioDeviceModule> device,
                   std::uint16_t index, unsigned channels, std::string identity)
      : device_(std::move(device)),
        index_(index),
        stereo_(channels == 2),
        identity_(std::move(identity)) {}
  OutputOnlyDevice(const OutputOnlyDevice&) = delete;
  OutputOnlyDevice& operator=(const OutputOnlyDevice&) = delete;
  int32_t Init() override {
    if (device_->Init() != 0 || !MatchesIdentity() ||
        device_->SetPlayoutDevice(index_) != 0) {
      return -1;
    }
    return device_->SetStereoPlayout(stereo_);
  }
  int32_t Terminate() override { return device_->Terminate(); }
  bool Initialized() const override { return device_->Initialized(); }
  int32_t ActiveAudioLayer(AudioLayer* layer) const override {
    return device_->ActiveAudioLayer(layer);
  }
  int32_t RegisterAudioCallback(webrtc::AudioTransport* transport) override {
    return device_->RegisterAudioCallback(transport);
  }
  int16_t PlayoutDevices() override { return 1; }
  int32_t PlayoutDeviceName(uint16_t index,
                            char name[webrtc::kAdmMaxDeviceNameSize],
                            char guid[webrtc::kAdmMaxGuidSize]) override {
    return index == 0 ? device_->PlayoutDeviceName(index_, name, guid) : -1;
  }
  int32_t SetPlayoutDevice(uint16_t index) override {
    return index == 0 && MatchesIdentity() ? device_->SetPlayoutDevice(index_)
                                           : -1;
  }
  int32_t SetPlayoutDevice(WindowsDeviceType) override { return -1; }
  int32_t PlayoutIsAvailable(bool* available) override {
    if (!available) {
      return -1;
    }
    *available = false;
    if (device_->Playing()) {
      *available = true;
      return 0;
    }
    if (device_->SetStereoPlayout(stereo_) != 0 ||
        device_->InitPlayout() != 0) {
      return -1;
    }
    *available = true;
    return device_->StopPlayout();
  }
  int32_t InitPlayout() override {
    if (!MatchesIdentity()) {
      return -1;
    }
    if (!device_->PlayoutIsInitialized() &&
        device_->SetStereoPlayout(stereo_) != 0) {
      return -1;
    }
    return device_->InitPlayout();
  }
  bool PlayoutIsInitialized() const override {
    return device_->PlayoutIsInitialized();
  }
  int32_t StartPlayout() override { return device_->StartPlayout(); }
  int32_t StopPlayout() override { return device_->StopPlayout(); }
  bool Playing() const override { return device_->Playing(); }
  int32_t InitSpeaker() override { return device_->InitSpeaker(); }
  bool SpeakerIsInitialized() const override {
    return device_->SpeakerIsInitialized();
  }
  int32_t StereoPlayoutIsAvailable(bool* available) const override {
    if (!available) {
      return -1;
    }
    if (!stereo_) {
      *available = false;
      return 0;
    }
    return device_->StereoPlayoutIsAvailable(available);
  }
  int32_t SetStereoPlayout(bool enabled) override {
    return enabled == stereo_ ? device_->SetStereoPlayout(enabled) : -1;
  }
  int32_t StereoPlayout(bool* enabled) const override {
    return device_->StereoPlayout(enabled);
  }
  int32_t PlayoutDelay(uint16_t* delay) const override {
    return device_->PlayoutDelay(delay);
  }

  int16_t RecordingDevices() override { return 0; }
  int32_t RecordingDeviceName(uint16_t,
                              char name[webrtc::kAdmMaxDeviceNameSize],
                              char guid[webrtc::kAdmMaxGuidSize]) override {
    if (name) {
      name[0] = '\0';
    }
    if (guid) {
      guid[0] = '\0';
    }
    return -1;
  }
  int32_t SetRecordingDevice(uint16_t) override { return -1; }
  int32_t SetRecordingDevice(WindowsDeviceType) override { return -1; }
  int32_t RecordingIsAvailable(bool* available) override {
    if (!available) {
      return -1;
    }
    *available = false;
    return 0;
  }
  int32_t InitRecording() override { return -1; }
  bool RecordingIsInitialized() const override { return false; }
  int32_t StartRecording() override { return -1; }
  int32_t StopRecording() override { return 0; }
  bool Recording() const override { return false; }
  int32_t InitMicrophone() override { return -1; }
  bool MicrophoneIsInitialized() const override { return false; }
  int32_t StereoRecordingIsAvailable(bool* available) const override {
    if (!available) {
      return -1;
    }
    *available = false;
    return 0;
  }
  int32_t SetStereoRecording(bool enabled) override { return enabled ? -1 : 0; }
  int32_t StereoRecording(bool* enabled) const override {
    if (!enabled) {
      return -1;
    }
    *enabled = false;
    return 0;
  }

  int32_t SpeakerVolumeIsAvailable(bool* available) override {
    return Unavailable(available);
  }
  int32_t MicrophoneVolumeIsAvailable(bool* available) override {
    return Unavailable(available);
  }
  int32_t SpeakerMuteIsAvailable(bool* available) override {
    return Unavailable(available);
  }
  int32_t MicrophoneMuteIsAvailable(bool* available) override {
    return Unavailable(available);
  }
  int32_t SetSpeakerVolume(uint32_t) override { return -1; }
  int32_t SetMicrophoneVolume(uint32_t) override { return -1; }
  int32_t SetSpeakerMute(bool) override { return -1; }
  int32_t SetMicrophoneMute(bool) override { return -1; }
  int32_t SpeakerVolume(uint32_t* value) const override {
    return NoVolume(value);
  }
  int32_t MaxSpeakerVolume(uint32_t* value) const override {
    return NoVolume(value);
  }
  int32_t MinSpeakerVolume(uint32_t* value) const override {
    return NoVolume(value);
  }
  int32_t MicrophoneVolume(uint32_t* value) const override {
    return NoVolume(value);
  }
  int32_t MaxMicrophoneVolume(uint32_t* value) const override {
    return NoVolume(value);
  }
  int32_t MinMicrophoneVolume(uint32_t* value) const override {
    return NoVolume(value);
  }
  int32_t SpeakerMute(bool* value) const override {
    if (value) {
      *value = false;
    }
    return -1;
  }
  int32_t MicrophoneMute(bool* value) const override {
    if (value) {
      *value = false;
    }
    return -1;
  }

 private:
  bool MatchesIdentity() const {
    char name[webrtc::kAdmMaxDeviceNameSize]{};
    char guid[webrtc::kAdmMaxGuidSize]{};
    return device_->PlayoutDeviceName(index_, name, guid) == 0 &&
           std::string_view(*guid ? guid : name) == identity_;
  }
  static int32_t Unavailable(bool* value) {
    if (!value) {
      return -1;
    }
    *value = false;
    return 0;
  }
  static int32_t NoVolume(uint32_t* value) {
    if (value) {
      *value = 0;
    }
    return -1;
  }
  const webrtc::scoped_refptr<webrtc::AudioDeviceModule> device_;
  const std::uint16_t index_;
  const bool stereo_;
  const std::string identity_;
};

}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_LIBS_MEDIA_OUTPUT_ONLY_DEVICE_H_
