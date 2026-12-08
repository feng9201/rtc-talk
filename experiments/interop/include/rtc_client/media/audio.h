// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file audio.h
 * @brief Explicit result values for the isolated diagnostic audio backend.
 */

#ifndef RTC_RK_CLIENT_INTEROP_MEDIA_AUDIO_H_
#define RTC_RK_CLIENT_INTEROP_MEDIA_AUDIO_H_

#include <cmath>
#include <functional>
#include <memory>
#include <string>

#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/protocol/message.h"

#if defined(__GNUC__)
#define RTC_AUDIO_API __attribute__((visibility("default")))
#else
#define RTC_AUDIO_API
#endif

namespace rtc_client::media {
using Json = protocol::Json;

/** A media operation's fixed error code and internal payload; code 0 is
 * success. */
struct Result {
  int code = 0;
  Json data = Json::object();
};

/** Explicit device profile. Gain is digital; hardware mixers are never changed.
 */
struct AudioOptions {
  std::string backend = "alsa";
  std::string recording_device;
  std::string playout_device;
  double playout_gain = 0.1;
  unsigned playout_channels = 1;
};

inline bool ValidPlayoutChannels(unsigned channels) noexcept {
  return channels == 1 || channels == 2;
}

inline bool ValidPlayoutGain(double gain) noexcept {
  return std::isfinite(gain) && gain >= 0.0 && gain <= 1.0;
}

inline bool DeviceRunning(bool capture_required, bool playout_required,
                          bool recording, bool playing) noexcept {
  return (!capture_required || recording) && (!playout_required || playing);
}

/**
 * Audio-only diagnostic backend, confined to one worker.
 * SDP and SDK objects never enter UI events. Mixed offers reject all video.
 * All expected failures are Result values, not exceptions.
 */
class Audio {
 public:
  using Event = std::function<void(std::string, Json)>;

  Audio() = default;
  virtual ~Audio() = default;
  Audio(const Audio&) = delete;
  Audio& operator=(const Audio&) = delete;
  Audio(Audio&&) = delete;
  Audio& operator=(Audio&&) = delete;

  virtual Result Offer() = 0;
  virtual Result Accept(const std::string& answer) = 0;
  virtual Result Answer(const std::string& offer) = 0;
  virtual Result Mute(bool muted) = 0;
  virtual Result SetGain(double gain) = 0;
  virtual Result Devices() = 0;
  virtual Result Stats() = 0;
};

using AudioFactory = std::function<std::unique_ptr<Audio>(
    const AudioOptions&, const Json& ice, std::shared_ptr<MicrophoneGate>,
    Audio::Event)>;

/** Returns nullptr when configuration or SDK initialization fails. */
RTC_AUDIO_API std::unique_ptr<Audio> MakeWebRtcAudio(
    const AudioOptions&, const Json& ice, std::shared_ptr<MicrophoneGate>,
    Audio::Event);
}  // namespace rtc_client::media

#undef RTC_AUDIO_API
#endif  // RTC_RK_CLIENT_INTEROP_MEDIA_AUDIO_H_
