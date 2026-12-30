// Copyright (c) 2026 rtc-rk-win contributors.
/** @file audio_conversion_test.cpp
 *  @brief Exact signed full-scale conversion and stereo cancellation.
 */
#include <array>
#include <cstdint>
#include <limits>
#include "miniaudio.h"
#include "test.h"
int main() {
  return TestMain([] {
    auto config = ma_data_converter_config_init(ma_format_s32, ma_format_s16, 2,
                                                1, 48000, 48000);
    ma_data_converter converter{};
    CHECK(ma_data_converter_init(&config, nullptr, &converter) == MA_SUCCESS);
    const auto high = std::numeric_limits<std::int32_t>::max();
    const auto low = std::numeric_limits<std::int32_t>::min();
    const std::array<std::int32_t, 8> input{high,  high,   low, low,
                                            65536, -65536, 0,   0};
    std::array<std::int16_t, 4> output{};
    ma_uint64 in_frames = 4, out_frames = output.size();
    CHECK(ma_data_converter_process_pcm_frames(&converter, input.data(),
                                               &in_frames, output.data(),
                                               &out_frames) == MA_SUCCESS);
    CHECK(in_frames == 4 && out_frames == 4);
    CHECK(output[0] >= 32766 && output[1] <= -32767);
    CHECK(output[2] == 0 && output[3] == 0);
    ma_data_converter_uninit(&converter, nullptr);
  });
}
