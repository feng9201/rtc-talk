// Copyright (c) 2026 rtc-rk-win contributors.
/** @file h264_access_unit_test.cpp
 *  @brief Actual binary Annex-B boundaries and all-or-nothing rejection.
 */
#include "rtc_client/video/h264_access_unit.h"
#include <string>
#include <string_view>
#include "test.h"
using std::literals::string_view_literals::operator""sv;
int main() {
  return TestMain([] {
    const auto input =
        "\0\0\0\1\x67\x42\x80\0\0\1\x68\x80\0\0\0\1\x65\x88\x80\0\0"sv;
    const auto result = rtc_client::InspectH264AccessUnit(input);
    CHECK(result.error == rtc_client::H264InputError::kNone);
    CHECK(result.count == 3 && result.has_sps && result.has_pps &&
          result.has_idr && result.has_vcl);
    CHECK(result.nals[0].offset == 4 && result.nals[0].size == 3);
    CHECK(result.nals[2].size == 3);
    CHECK(rtc_client::InspectH264AccessUnit("\0\0\1\x61\x80"sv).has_vcl);
    for (const auto invalid :
         {""sv, "\0\0\1"sv, "\0\0\1\x80\x80"sv, "\0\0\1\x7c\x85"sv,
          "\0\0\0\2\x65\x80"sv, "garbage\0\0\1\x65\x80"sv,
          "\0\0\1\x65\x80\0\0\1"sv}) {
      const auto failure = rtc_client::InspectH264AccessUnit(invalid);
      CHECK(failure.error != rtc_client::H264InputError::kNone &&
            failure.count == 0);
    }
    std::string too_many;
    for (std::size_t index = 0; index <= rtc_client::kMaxH264Nalus; ++index) {
      too_many.append("\0\0\1\x61\x80", 5);
    }
    CHECK(rtc_client::InspectH264AccessUnit(too_many).error ==
          rtc_client::H264InputError::kCapacity);
    CHECK(rtc_client::InspectH264AccessUnit(
              std::string(rtc_client::kMaxH264AccessUnitBytes + 1, 'x'))
              .error == rtc_client::H264InputError::kTooLarge);
  });
}
