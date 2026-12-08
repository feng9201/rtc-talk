// Copyright (c) 2026 rtc-rk-win contributors.
/** @file output_only_device_test.cpp
 *  @brief SDK auto-configuration cannot access capture or mixer writes.
 */
#include "output_only_device.h"

#include <cstdint>
#include <cstring>

#include "api/audio/audio_device.h"
#include "api/make_ref_counted.h"
#include "modules/audio_device/include/audio_device_default.h"
#include "test.h"

namespace {
struct Calls {
  int capture = 0;
  int mixer = 0;
  unsigned selected = 0;
  bool stereo = false;
  bool playing = false;
  bool changed_identity = false;
};

// No hardware or generated audio. A spy detects any forbidden SDK forwarding.
class SpyDevice : public webrtc::webrtc_impl::AudioDeviceModuleDefault<
                      webrtc::AudioDeviceModule> {
 public:
  explicit SpyDevice(Calls& calls) : calls_(calls) {}
  int32_t PlayoutDeviceName(uint16_t index,
                            char name[webrtc::kAdmMaxDeviceNameSize],
                            char guid[webrtc::kAdmMaxGuidSize]) override {
    if (index != 3) {
      return -1;
    }
    std::strcpy(
        name, calls_.changed_identity ? "replaced-output" : "verified-output");
    guid[0] = '\0';
    return 0;
  }
  int32_t SetPlayoutDevice(uint16_t index) override {
    calls_.selected = index;
    return 0;
  }
  int32_t SetStereoPlayout(bool enabled) override {
    calls_.stereo = enabled;
    return 0;
  }
  int32_t StereoPlayout(bool* enabled) const override {
    *enabled = calls_.stereo;
    return 0;
  }
  int32_t StartPlayout() override {
    calls_.playing = true;
    return 0;
  }
  int32_t StopPlayout() override {
    calls_.playing = false;
    return 0;
  }
  bool Playing() const override { return calls_.playing; }
  int32_t InitRecording() override {
    ++calls_.capture;
    return 0;
  }
  int32_t StartRecording() override {
    ++calls_.capture;
    return 0;
  }
  int32_t InitMicrophone() override {
    ++calls_.capture;
    return 0;
  }
  int32_t SetRecordingDevice(uint16_t) override {
    ++calls_.capture;
    return 0;
  }
  int16_t RecordingDevices() override {
    ++calls_.capture;
    return 1;
  }
  int32_t SetSpeakerVolume(uint32_t) override {
    ++calls_.mixer;
    return 0;
  }
  int32_t SetMicrophoneVolume(uint32_t) override {
    ++calls_.mixer;
    return 0;
  }
  int32_t SetSpeakerMute(bool) override {
    ++calls_.mixer;
    return 0;
  }
  int32_t SetMicrophoneMute(bool) override {
    ++calls_.mixer;
    return 0;
  }

 private:
  Calls& calls_;
};
}  // namespace

int main() {
  return TestMain([] {
    Calls calls;
    auto real = webrtc::make_ref_counted<SpyDevice>(calls);
    auto view = webrtc::make_ref_counted<rtc_client::media::OutputOnlyDevice>(
        real, 3, 2, "verified-output");
    CHECK(view->Init() == 0);
    CHECK(view->PlayoutDevices() == 1);
    CHECK(view->SetPlayoutDevice(static_cast<std::uint16_t>(0)) == 0);
    CHECK(calls.selected == 3 && calls.stereo);
    CHECK(view->SetPlayoutDevice(static_cast<std::uint16_t>(1)) == -1);
    CHECK(view->SetStereoPlayout(false) == -1 && calls.stereo);
    CHECK(view->StartPlayout() == 0 && calls.playing);
    CHECK(view->StopPlayout() == 0 && !calls.playing);
    CHECK(view->RecordingDevices() == 0);
    CHECK(view->SetRecordingDevice(static_cast<std::uint16_t>(0)) == -1);
    CHECK(view->InitMicrophone() == -1);
    CHECK(view->InitRecording() == -1);
    CHECK(view->StartRecording() == -1);
    CHECK(!view->Recording() && !view->RecordingIsInitialized());
    bool recording = true;
    CHECK(view->RecordingIsAvailable(&recording) == 0 && !recording);
    CHECK(view->StereoRecording(&recording) == 0 && !recording);
    CHECK(view->SetSpeakerVolume(100) == -1);
    CHECK(view->SetMicrophoneVolume(100) == -1);
    CHECK(view->SetSpeakerMute(false) == -1);
    CHECK(view->SetMicrophoneMute(false) == -1);
    CHECK(calls.capture == 0 && calls.mixer == 0);
    calls.changed_identity = true;
    CHECK(view->SetPlayoutDevice(static_cast<std::uint16_t>(0)) == -1);
    CHECK(view->InitPlayout() == -1);
  });
}
