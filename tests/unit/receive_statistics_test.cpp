// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receive_statistics_test.cpp
 *  @brief Missing values and overflow must not become plausible partial totals.
 */
#include "rtc_client/media/receive_statistics.h"
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>
#include "test.h"

namespace media = rtc_client::media;
int main() {
  return TestMain([] {
    CHECK(media::SummarizeAudioStatistics({}).available == 0);
    std::vector<media::AudioStreamStatistics> streams{{10, 100, -2, 0.02},
                                                      {20, 300, 1, 0.05}};
    auto result = media::SummarizeAudioStatistics(streams);
    CHECK(result.available == 15 && result.streams == 2);
    CHECK(result.packets == 30 && result.bytes == 400 && result.lost == -1);
    CHECK(result.max_jitter_seconds == 0.05);
    streams[0].packets.reset();
    streams[0].jitter_seconds = std::numeric_limits<double>::quiet_NaN();
    result = media::SummarizeAudioStatistics(streams);
    CHECK(result.available == (media::kBytesAvailable | media::kLossAvailable));
    CHECK(result.packets == 0 && result.max_jitter_seconds == 0 &&
          result.bytes == 400);
    streams[0] = {std::numeric_limits<std::uint64_t>::max(),
                  std::numeric_limits<std::uint64_t>::max(),
                  std::numeric_limits<std::int64_t>::max(), -0.1};
    result = media::SummarizeAudioStatistics(streams);
    CHECK(result.available == 0 && result.packets == 0 && result.bytes == 0 &&
          result.lost == 0);
    streams[0].lost = std::numeric_limits<std::int64_t>::min();
    streams[1].lost = -1;
    CHECK(!(media::SummarizeAudioStatistics(streams).available &
            media::kLossAvailable));
    streams = {{0, 0, 0, 0.0}};
    CHECK(media::SummarizeAudioStatistics(streams).available == 15);
    streams.resize(257);
    CHECK(media::SummarizeAudioStatistics(streams).available == 0);
  });
}
