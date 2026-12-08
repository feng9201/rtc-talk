// Copyright (c) 2026 rtc-rk-win contributors.
/** @file credential.h
 *  @brief Identity-adapter result with a conservative monotonic deadline.
 */
#ifndef RTC_RK_CLIENT_IDENTITY_CREDENTIAL_H_
#define RTC_RK_CLIENT_IDENTITY_CREDENTIAL_H_

#include <chrono>
#include <string>

namespace rtc_client::identity {
struct Credential {
  std::string token;
  std::chrono::steady_clock::time_point expires_at;
};
}  // namespace rtc_client::identity
#endif  // RTC_RK_CLIENT_IDENTITY_CREDENTIAL_H_
