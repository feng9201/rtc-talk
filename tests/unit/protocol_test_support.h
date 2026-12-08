// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file protocol_test_support.h
 * @brief Checked protocol decoding for valid test fixtures.
 */

#ifndef RTC_RK_TESTS_UNIT_PROTOCOL_TEST_SUPPORT_H_
#define RTC_RK_TESTS_UNIT_PROTOCOL_TEST_SUPPORT_H_

#include <string_view>
#include <utility>

#include "rtc_client/protocol/message.h"
#include "test.h"

inline rtc_client::protocol::Message DecodeChecked(std::string_view text) {
  auto message = rtc_client::protocol::Decode(text);
  CHECK(message.has_value());
  return std::move(*message);
}

#endif  // RTC_RK_TESTS_UNIT_PROTOCOL_TEST_SUPPORT_H_
