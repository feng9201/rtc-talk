// Copyright (c) 2026 rtc-rk-win contributors.
/** @file mpp_h264_device_test.cpp
 *  @brief Explicit real MPP decode, NV12 layout and post-context buffer lease.
 */
#include <fcntl.h>
#include <chrono>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include "rtc_client/video/h264_access_unit.h"
#include "rtc_client/video/mpp_h264_decoder.h"
#include "test.h"
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 2);
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    CHECK(input.good());
    const auto size = input.tellg();
    CHECK(size > 0 && size <= static_cast<std::streamoff>(
                                  rtc_client::kMaxH264AccessUnitBytes));
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    input.read(bytes.data(), size);
    CHECK(input.good());
    const auto au = rtc_client::InspectH264AccessUnit(bytes);
    CHECK(au.error == rtc_client::H264InputError::kNone && au.has_sps &&
          au.has_pps && au.has_idr);
    auto budget = std::make_shared<rtc_client::VideoBudget>();
    rtc_client::MppDecodeStatus status;
    int native_error = 0;
    auto decoder =
        rtc_client::MppH264Decoder::Open(budget, 1, &status, &native_error);
    if (!decoder) {
      std::cerr << "MPP open status=" << static_cast<int>(status)
                << " native=" << native_error << '\n';
    }
    CHECK(decoder);
    CHECK(decoder->Put(bytes, 0x12345678, true) ==
          rtc_client::MppDecodeStatus::kOk);
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    std::shared_ptr<const rtc_client::DecodedFrame> frame;
    while (!frame && std::chrono::steady_clock::now() < deadline) {
      const auto output = decoder->Take();
      if (output.status != rtc_client::MppDecodeStatus::kOk &&
          output.status != rtc_client::MppDecodeStatus::kPending) {
        std::cerr << "MPP poll status=" << static_cast<int>(output.status)
                  << " native=" << decoder->native_error() << '\n';
        CHECK(false);
      }
      frame = output.frame;
      if (!frame) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
    }
    CHECK(frame);
    const auto description = frame->description();
    CHECK(description.width == 320 && description.height == 240);
    CHECK(description.format == rtc_client::PixelFormat::kNv12 &&
          description.generation == 1);
    CHECK(description.rtp_timestamp == 0x12345678);
    CHECK(fcntl(description.fd, F_GETFD) >= 0);
    CHECK(budget->usage().streams == 1);
    decoder.reset();
    CHECK(fcntl(description.fd, F_GETFD) >= 0 && budget->usage().streams == 1);
    std::cout << "MPP decoded " << description.width << 'x'
              << description.height << " NV12 stride=" << description.y_stride
              << " rows=" << description.allocated_y_rows
              << " bytes=" << description.allocation_bytes
              << " fd retained after context shutdown\n";
    frame.reset();
    CHECK(budget->usage().streams == 0);
  });
}
