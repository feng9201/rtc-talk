// Copyright (c) 2026 rtc-rk-win contributors.
/** @file audio_path_gate.h
 *  @brief Owner-thread admission and exclusive audible-path selection.
 */
#ifndef RTC_RK_CLIENT_MEDIA_AUDIO_PATH_GATE_H_
#define RTC_RK_CLIENT_MEDIA_AUDIO_PATH_GATE_H_
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <optional>
namespace rtc_client::media {
/** Two paths may coexist, but only one receives master gain. IDs never reuse
 * within a host, so late selection/removal cannot affect a replacement path.
 * No SDK callbacks here; the host applies changes on its signaling thread.
 */
class AudioPathGate final {
 public:
  std::optional<std::uint64_t> Add() {
    for (auto& slot : slots_) {
      if (slot == 0 && next_ < std::numeric_limits<std::uint64_t>::max()) {
        slot = ++next_;
        return slot;
      }
    }
    return std::nullopt;
  }
  bool Select(std::uint64_t id) {
    if (!Contains(id)) {
      return false;
    }
    active_ = id;
    return true;
  }
  bool Silence(std::uint64_t id) {
    if (!Contains(id)) {
      return false;
    }
    if (active_ == id) {
      active_ = 0;
    }
    return true;
  }
  bool Remove(std::uint64_t id) {
    for (auto& slot : slots_) {
      if (id != 0 && slot == id) {
        slot = 0;
        if (active_ == id) {
          active_ = 0;
        }
        return true;
      }
    }
    return false;
  }
  bool SetMasterGain(double gain) {
    if (!std::isfinite(gain) || gain < 0 || gain > 1) {
      return false;
    }
    gain_ = gain;
    return true;
  }
  double Gain(std::uint64_t id) const {
    return Contains(id) && active_ == id ? gain_ : 0;
  }

 private:
  bool Contains(std::uint64_t id) const {
    return id != 0 && (slots_[0] == id || slots_[1] == id);
  }
  std::array<std::uint64_t, 2> slots_{};
  std::uint64_t next_ = 0, active_ = 0;
  double gain_ = 0.25;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_AUDIO_PATH_GATE_H_
