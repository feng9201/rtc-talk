#pragma once
#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/protocol/message.h"
#include <functional>
#include <memory>
#include <stdexcept>
#include <cmath>

namespace rtc_client::media {
#if defined(__GNUC__)
#define RTC_AUDIO_API __attribute__((visibility("default")))
#else
#define RTC_AUDIO_API
#endif
using Json = protocol::Json;
struct AudioOptions {
  std::string backend{"alsa"}, recording_device, playout_device;
  // Digital per-track gain only. Never changes ALSA/Pulse hardware controls.
  double playout_gain{0.1};
  unsigned playout_channels{1};
};
inline bool valid_playout_channels(unsigned channels) noexcept {return channels==1 || channels==2;}
inline bool valid_playout_gain(double gain) noexcept {
  return std::isfinite(gain) && gain >= 0.0 && gain <= 1.0;
}
inline bool device_running(bool capture_required, bool playout_required,
                           bool recording, bool playing) noexcept {
  return (!capture_required || recording) && (!playout_required || playing);
}
class RTC_AUDIO_API Error : public std::runtime_error {
 public:
  explicit Error(int code) : std::runtime_error("media operation failed"), code(code) {}
  const int code;
};
// Confined to ONE media worker. No SDK objects or raw SDP cross into UI events.
// This phase supports SFU Opus only; mixed offers retain all SDP sections and
// reject only video. A3 installs a real decoder before advertising video.
class Audio {
 public:
  using Event = std::function<void(std::string, Json)>;
  virtual ~Audio() = default;
  virtual Json offer() = 0;
  virtual void accept(const std::string& answer) = 0;
  virtual Json answer(const std::string& offer) = 0;
  virtual void mute(bool muted) = 0;
  virtual void set_gain(double gain) = 0;
  virtual Json devices() = 0;
  virtual Json stats() = 0;
};
using AudioFactory = std::function<std::unique_ptr<Audio>(const AudioOptions&,
    const Json& ice, std::shared_ptr<MicrophoneGate>, Audio::Event)>;
RTC_AUDIO_API std::unique_ptr<Audio> make_webrtc_audio(const AudioOptions&, const Json& ice,
    std::shared_ptr<MicrophoneGate>, Audio::Event);
#undef RTC_AUDIO_API
}  // namespace rtc_client::media
