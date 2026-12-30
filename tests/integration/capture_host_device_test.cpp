// Copyright (c) 2026 rtc-rk-win contributors.
/** @file capture_host_device_test.cpp
 *  @brief Real miniaudio -> ADM -> factory capture, without a room or
 * publisher.
 */
#include <chrono>
#include <iostream>
#include <memory>
#include <thread>
#include "rtc_client/media/receiver.h"
#include "test.h"
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 3 ||
          (argc == 4 && std::string(argv[3]) == "--expect-unavailable"));
    const bool unavailable = argc == 4;
    const auto outputs = rtc_client::media::ListWebRtcOutputDevices();
    CHECK(outputs.error == rtc_client::media::ReceiveError::kNone);
    const std::string output = argv[1];
    bool found = false;
    for (const auto& device : outputs.devices) {
      std::cout << "output=" << device.identity << '\n';
      found |= device.identity == output;
    }
    // This test never starts playback. Still bind one exact existing output,
    // because the production host deliberately requires an explicit profile.
    CHECK(found);
    for (int cycle = 0; cycle < 2; ++cycle) {
      rtc_client::media::ReceiverOptions options;
      options.output.identity = output;
      options.capture = rtc_client::media::CaptureProfile{argv[2], 1};
      options.capture_gate = std::make_shared<rtc_client::MicrophoneGate>();
      rtc_client::media::ReceiveError error{};
      auto receiver = rtc_client::media::MakeWebRtcReceiver(options, &error);
      std::cout << "initialize_error=" << static_cast<int>(error) << '\n';
      CHECK(receiver && error == rtc_client::media::ReceiveError::kNone);
      if (unavailable) {
        const auto status = receiver->snapshot();
        CHECK(status.error == rtc_client::media::ReceiveError::kNone);
        CHECK(status.capture.error == rtc_client::media::CaptureError::kDevice);
        CHECK(!status.recording && !status.capture.running &&
              !options.capture_gate->is_open());
        std::cout << "cycle=" << cycle
                  << " capture_error=" << static_cast<int>(status.capture.error)
                  << " receiver_error=" << static_cast<int>(status.error)
                  << '\n';
        continue;
      }
      std::this_thread::sleep_for(std::chrono::seconds(2));
      auto status = receiver->snapshot();
      const auto deadline =
          std::chrono::steady_clock::now() + std::chrono::seconds(1);
      while (!status.capture.counters_available &&
             std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
        status = receiver->snapshot();
      }
      CHECK(status.capture.configured && status.capture.running &&
            status.recording);
      CHECK(!status.playing && !options.capture_gate->is_open());
      CHECK(status.capture.error == rtc_client::media::CaptureError::kNone);
      CHECK(status.capture.counters_available);
      CHECK(status.capture.blocks > 100 &&
            status.capture.samples == status.capture.blocks * 480);
      std::cout << "cycle=" << cycle << " blocks=" << status.capture.blocks
                << " samples=" << status.capture.samples
                << " nonzero=" << status.capture.nonzero_samples << '\n';
      receiver.reset();  // Next cycle must reopen the same real input.
    }
  });
}
