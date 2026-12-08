// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_startup.h
 *  @brief Bounded startup stage events using the process monotonic clock.
 */
#ifndef RTC_RK_CLIENT_LOGGING_VIDEO_STARTUP_H_
#define RTC_RK_CLIENT_LOGGING_VIDEO_STARTUP_H_
#include <cstdint>
#include <string_view>
namespace rtc_client::logging {
enum class VideoStage {
  kSourceOn,
  kSourceOff,
  kFrameReady,
  kPresented,
  kQtReady,
  kRouteBound,
  kDecodeInput,
  kDecodeOutput,
  kDecodeBlocked,
  kDecodeResumed,
  kKeyframeRequested
};
// MID correlates events only; never logs UID, SDP, credentials or media data.
// QtReady means the aperture was enabled, not physical display acceptance.
void EmitVideoStage(VideoStage stage, std::uint64_t generation,
                    std::uint64_t scene, std::uint32_t view,
                    std::string_view mid, std::uint32_t source_id = 0,
                    std::uint32_t rtp_timestamp = 0) noexcept;
// Report selected topology without logging member identifiers.
void EmitVideoSelection(std::uint64_t generation, std::uint32_t count,
                        bool same_member) noexcept;
}  // namespace rtc_client::logging
#endif  // RTC_RK_CLIENT_LOGGING_VIDEO_STARTUP_H_
