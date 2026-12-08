// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receive_statistics.cpp
 *  @brief Overflow-safe aggregation without SDK types or JSON.
 */
#include "rtc_client/media/receive_statistics.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace rtc_client::media {
namespace {
bool AddUnsigned(std::uint64_t value, std::uint64_t* sum) {
  if (value > std::numeric_limits<std::uint64_t>::max() - *sum) {
    return false;
  }
  *sum += value;
  return true;
}
bool AddSigned(std::int64_t value, std::int64_t* sum) {
  if ((value > 0 && *sum > std::numeric_limits<std::int64_t>::max() - value) ||
      (value < 0 && *sum < std::numeric_limits<std::int64_t>::min() - value)) {
    return false;
  }
  *sum += value;
  return true;
}
}  // namespace
AudioStatistics SummarizeAudioStatistics(
    const std::vector<AudioStreamStatistics>& streams) {
  AudioStatistics result;
  if (streams.empty() || streams.size() > 256) {
    return result;
  }
  result.streams = static_cast<std::uint32_t>(streams.size());
  result.available =
      kPacketsAvailable | kBytesAvailable | kLossAvailable | kJitterAvailable;
  for (const auto& stream : streams) {
    if (!stream.packets || !AddUnsigned(*stream.packets, &result.packets)) {
      result.available &= ~kPacketsAvailable;
    }
    if (!stream.bytes || !AddUnsigned(*stream.bytes, &result.bytes)) {
      result.available &= ~kBytesAvailable;
    }
    if (!stream.lost || !AddSigned(*stream.lost, &result.lost)) {
      result.available &= ~kLossAvailable;
    }
    if (!stream.jitter_seconds || !std::isfinite(*stream.jitter_seconds) ||
        *stream.jitter_seconds < 0) {
      result.available &= ~kJitterAvailable;
    } else {
      result.max_jitter_seconds =
          std::max(result.max_jitter_seconds, *stream.jitter_seconds);
    }
  }
  if (!(result.available & kPacketsAvailable)) {
    result.packets = 0;
  }
  if (!(result.available & kBytesAvailable)) {
    result.bytes = 0;
  }
  if (!(result.available & kLossAvailable)) {
    result.lost = 0;
  }
  if (!(result.available & kJitterAvailable)) {
    result.max_jitter_seconds = 0;
  }
  return result;
}
}  // namespace rtc_client::media
