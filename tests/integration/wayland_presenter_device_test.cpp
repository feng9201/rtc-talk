// Copyright (c) 2026 rtc-rk-win contributors.
/** @file wayland_presenter_device_test.cpp
 *  @brief Real MPP DMA-BUF import/commit/release on an isolated bottom layer.
 */
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include "rtc_client/video/mpp_h264_decoder.h"
#include "rtc_client/video/wayland_presenter.h"
#include "test.h"
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 2);
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    CHECK(input.good());
    const auto size = input.tellg();
    CHECK(size > 0 && size < 4 * 1024 * 1024);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    input.read(bytes.data(), size);
    CHECK(input.good());
    auto budget = std::make_shared<rtc_client::VideoBudget>();
    rtc_client::MppDecodeStatus decoded_status;
    auto decoder = rtc_client::MppH264Decoder::Open(budget, 1, &decoded_status);
    CHECK(decoder);
    CHECK(decoder->Put(bytes, 12345, true) == rtc_client::MppDecodeStatus::kOk);
    std::shared_ptr<const rtc_client::DecodedFrame> frame;
    auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!frame && std::chrono::steady_clock::now() < deadline) {
      auto output = decoder->Take();
      CHECK(output.status == rtc_client::MppDecodeStatus::kOk ||
            output.status == rtc_client::MppDecodeStatus::kPending);
      frame = std::move(output.frame);
      if (!frame)
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    CHECK(frame);
    decoder.reset();  // Stop producer before any presenter teardown.
    rtc_client::PresentStatus status;
    auto presenter = rtc_client::WaylandPresenter::Open(
        {1920, 1080, "/run/wayland-0"}, &status);
    if (!presenter)
      std::cerr << "Wayland open status=" << static_cast<int>(status) << '\n';
    CHECK(presenter);
    CHECK(presenter->SetView(1, {100, 100, 320, 240}, 1) ==
          rtc_client::PresentStatus::kOk);
    CHECK(presenter->Submit(1, frame) == rtc_client::PresentStatus::kPending);
    auto retained_frame = frame;
    frame.reset();
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (presenter->snapshot().acknowledged == 0 &&
           std::chrono::steady_clock::now() < deadline) {
      const auto pumped = presenter->Pump(10);
      if (pumped != rtc_client::PresentStatus::kOk)
        std::cerr << "Wayland pump status=" << static_cast<int>(pumped)
                  << " native=" << presenter->snapshot().native_error << '\n';
      CHECK(pumped == rtc_client::PresentStatus::kOk);
    }
    CHECK(presenter->snapshot().acknowledged == 1);
    CHECK(presenter->view_snapshot(1)->committed);
    const auto epoch = presenter->view_snapshot(1)->epoch;
    CHECK(presenter->SetView(1, {100, 100, 320, 240}, 1) ==
          rtc_client::PresentStatus::kOk);
    CHECK(presenter->view_snapshot(1)->committed &&
          presenter->view_snapshot(1)->epoch == epoch);
    // Resize the already imported still image without submitting another frame.
    CHECK(presenter->SetView(1, {120, 120, 400, 225}, 1) ==
          rtc_client::PresentStatus::kOk);
    CHECK(!presenter->view_snapshot(1)->committed);
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (!presenter->view_snapshot(1)->committed &&
           std::chrono::steady_clock::now() < deadline) {
      CHECK(presenter->Pump(10) == rtc_client::PresentStatus::kOk);
    }
    CHECK(presenter->view_snapshot(1)->committed);
    CHECK(presenter->snapshot().submitted == 1);
    CHECK(presenter->snapshot().inflight == 1);
    CHECK(presenter->Hide(1) == rtc_client::PresentStatus::kOk);
    CHECK(!presenter->view_snapshot(1)->committed);
    deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
    while (presenter->snapshot().inflight != 0 &&
           std::chrono::steady_clock::now() < deadline) {
      CHECK(presenter->Pump(10) == rtc_client::PresentStatus::kOk);
    }
    CHECK(presenter->snapshot().released == 1 &&
          presenter->snapshot().inflight == 0);
    CHECK(presenter->Hide(1) == rtc_client::PresentStatus::kOk);
    // Slot reuse is a new ownership epoch. Decoder generations belong to
    // independent sources and need not increase when another source returns.
    CHECK(presenter->SetView(1, {100, 100, 320, 240}, 2) ==
          rtc_client::PresentStatus::kOk);
    CHECK(presenter->SetView(1, {100, 100, 320, 240}, 1) ==
          rtc_client::PresentStatus::kInvalid);
    CHECK(presenter->Hide(1) == rtc_client::PresentStatus::kOk);
    CHECK(presenter->SetView(1, {100, 100, 320, 240}, 1) ==
          rtc_client::PresentStatus::kOk);
    CHECK(presenter->Submit(1, retained_frame) ==
          rtc_client::PresentStatus::kPending);
    deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
    while (presenter->snapshot().acknowledged < 3 &&
           std::chrono::steady_clock::now() < deadline) {
      CHECK(presenter->Pump(10) == rtc_client::PresentStatus::kOk);
    }
    CHECK(presenter->snapshot().acknowledged == 3);
    CHECK(presenter->Hide(1) == rtc_client::PresentStatus::kOk);
    retained_frame.reset();
    const auto closed = presenter->Close();
    if (closed != rtc_client::PresentStatus::kOk)
      std::cerr << "Wayland drain status=" << static_cast<int>(closed)
                << " inflight=" << presenter->snapshot().inflight << '\n';
    CHECK(closed == rtc_client::PresentStatus::kOk);
    const auto snapshot = presenter->snapshot();
    CHECK(snapshot.submitted == 2 && snapshot.released == 2 &&
          snapshot.inflight == 0 && snapshot.importing == 0);
    CHECK(budget->usage().streams == 0);
    presenter.reset();
    std::cout << "MPP NV12 -> Wayland import -> commit ack -> "
                 "wl_buffer.release; all frame leases returned\n";
  });
}
