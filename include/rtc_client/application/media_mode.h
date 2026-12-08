// Copyright (c) 2026 rtc-rk-win contributors.
/** @file media_mode.h
 *  @brief Startup preference; never represents negotiated media readiness.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_MEDIA_MODE_H_
#define RTC_RK_CLIENT_APPLICATION_MEDIA_MODE_H_

#include <cstdint>
#include <optional>
#include <string_view>

namespace rtc_client::application {
enum class MediaPreference { kAuto, kSfu, kP2p };
enum class MediaMode { kUnknown, kSfu, kP2p };
bool P2pReceiveAvailable() noexcept;
struct MediaModeSnapshot {
  std::uint64_t revision = 0;
  std::uint64_t generation = 0;
  MediaPreference preference = MediaPreference::kAuto;
  MediaMode actual = MediaMode::kUnknown;
  bool sfu_supported = true;
  bool p2p_supported = false;
  std::uint64_t transition_revision = 0;
  MediaMode target = MediaMode::kUnknown;
  std::uint32_t phase = 0, switch_error = 0;
  bool automatic_supported = false;
};

inline std::optional<MediaPreference> ParseMediaPreference(
    std::string_view value) {
  if (value == "auto") {
    return MediaPreference::kAuto;
  }
  if (value == "sfu") {
    return MediaPreference::kSfu;
  }
  if (value == "p2p") {
    return MediaPreference::kP2p;
  }
  return std::nullopt;
}

inline std::string_view MediaPreferenceName(MediaPreference value) {
  switch (value) {
    case MediaPreference::kAuto:
      return "auto";
    case MediaPreference::kSfu:
      return "sfu";
    case MediaPreference::kP2p:
      return "p2p";
  }
  return {};
}

// Build capability, independent of startup preference or negotiated readiness.
inline bool SupportedMediaPreference(MediaPreference value) {
  return value == MediaPreference::kAuto || value == MediaPreference::kSfu;
}
}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_MEDIA_MODE_H_
