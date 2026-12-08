// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receive_statistics.h
 *  @brief Non-secret audio inbound statistics with explicit availability.
 */
#ifndef RTC_RK_CLIENT_MEDIA_RECEIVE_STATISTICS_H_
#define RTC_RK_CLIENT_MEDIA_RECEIVE_STATISTICS_H_
#include <cstdint>
#include <optional>
#include <vector>

namespace rtc_client::media {
inline constexpr std::uint32_t kPacketsAvailable = 1;
inline constexpr std::uint32_t kBytesAvailable = 2;
inline constexpr std::uint32_t kLossAvailable = 4;
inline constexpr std::uint32_t kJitterAvailable = 8;
struct AudioStreamStatistics {
  std::optional<std::uint64_t> packets;
  std::optional<std::uint64_t> bytes;
  std::optional<std::int64_t> lost;
  std::optional<double> jitter_seconds;
};
struct AudioStatistics {
  std::uint64_t sample_id = 0;  // Successful reports in this receiver lifetime.
  std::uint64_t packets = 0;
  std::uint64_t bytes = 0;
  std::int64_t lost = 0;  // May be negative per RTP reporting semantics.
  double max_jitter_seconds = 0;
  std::uint32_t streams = 0;
  std::uint32_t available =
      0;  // A metric must be valid for EVERY audio stream.
};
/** At most 256 audio streams. Missing/invalid/overflowed metrics have a clear
 * availability bit and zero storage; no partial sums masquerade as totals.
 */
AudioStatistics SummarizeAudioStatistics(
    const std::vector<AudioStreamStatistics>& streams);
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_RECEIVE_STATISTICS_H_
