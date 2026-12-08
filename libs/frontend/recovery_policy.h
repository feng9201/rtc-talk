// Copyright (c) 2026 rtc-rk-win contributors.
/** @file recovery_policy.h
 *  @brief Bounded reconnect budget, separate from a single session runtime.
 */
#ifndef RTC_RK_CLIENT_FRONTEND_RECOVERY_POLICY_H_
#define RTC_RK_CLIENT_FRONTEND_RECOVERY_POLICY_H_
#include <chrono>
#include <cstdint>
#include <optional>
#include "rtc_client/client_api.h"
namespace rtc_client::frontend {
class RecoveryPolicy final {
 public:
  static bool Transient(std::uint32_t error) {
    return error == RTC_CLIENT_ERROR_NETWORK ||
           error == RTC_CLIENT_ERROR_TIMEOUT;
  }
  std::optional<std::chrono::milliseconds> Next(unsigned jitter) {
    if (attempt_ >= 5)
      return std::nullopt;
    const auto delay = 500u << attempt_++;
    return std::chrono::milliseconds(delay + delay * (jitter % 201) / 1000);
  }
  void Disconnected() { stable_since_.reset(); }
  void Running(std::chrono::steady_clock::time_point now) {
    if (!stable_since_)
      stable_since_ = now;
    if (now - *stable_since_ >= std::chrono::seconds(30))
      attempt_ = 0;
  }
  unsigned attempt() const { return attempt_; }

 private:
  unsigned attempt_ = 0;
  std::optional<std::chrono::steady_clock::time_point> stable_since_;
};
}  // namespace rtc_client::frontend
#endif  // RTC_RK_CLIENT_FRONTEND_RECOVERY_POLICY_H_
