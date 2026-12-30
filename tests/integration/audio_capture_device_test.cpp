// Copyright (c) 2026 rtc-rk-win contributors.
/** @file audio_capture_device_test.cpp
 *  @brief Actual product capture blocks, native-format guard and stop barrier.
 */
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <thread>
#include "rtc_client/media/audio_capture.h"
#include "test.h"
namespace {
struct Sink {
  std::uint64_t samples = 0;
  bool invalid = false;
};
void Consume(void* context, const std::int16_t*, std::size_t frames) noexcept {
  auto& sink = *static_cast<Sink*>(context);
  sink.invalid |= frames != 480;
  sink.samples += frames;
}
}  // namespace
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 2);
    Sink sink;
    rtc_client::media::CaptureError error{};
    auto capture = rtc_client::media::AudioCapture::Create(argv[1], Consume,
                                                           &sink, &error);
    CHECK(capture && error == rtc_client::media::CaptureError::kNone);
    CHECK(!capture->snapshot().running);
    CHECK(capture->Start());
    for (int sample = 0; sample < 300; ++sample) {
      const auto live = capture->snapshot();
      if (live.counters_available) {
        CHECK(live.samples == live.blocks * 480);
        CHECK(live.nonzero_samples <= live.samples);
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    capture->Stop();
    const auto stats = capture->snapshot();
    CHECK(!stats.running &&
          stats.error == rtc_client::media::CaptureError::kNone);
    CHECK(stats.counters_available);
    CHECK(stats.blocks > 100 && stats.samples == stats.blocks * 480);
    CHECK(!sink.invalid && sink.samples == stats.samples);
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    CHECK(capture->snapshot().samples == stats.samples &&
          sink.samples == stats.samples);
    std::cout << "blocks=" << stats.blocks << " samples=" << stats.samples
              << " nonzero=" << stats.nonzero_samples << " peak=" << stats.peak
              << '\n';
    CHECK(capture->Start());
    std::this_thread::sleep_for(std::chrono::milliseconds(100));
    capture->Stop();
    CHECK(capture->snapshot().samples > stats.samples);
  });
}
