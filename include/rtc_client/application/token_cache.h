// Copyright (c) 2026 rtc-rk-win contributors.
/** @file token_cache.h
 *  @brief Thread-safe expiring endpoint-scoped credential cache.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_TOKEN_CACHE_H_
#define RTC_RK_CLIENT_APPLICATION_TOKEN_CACHE_H_

#include <chrono>
#include <mutex>
#include <optional>
#include <string>

#include "rtc_client/application/credentials.h"

namespace rtc_client::application {

/**
 * One immutable authorized endpoint; refresh is supplied by an external
 * identity adapter. Expiry is a conservative steady-clock deadline derived
 * from a validated credential, not inferred by decoding an unverified JWT.
 * Clear prevents future reads; it cannot revoke previously copied credentials.
 */
class TokenCache final : public TokenProvider {
 public:
  explicit TokenCache(std::string endpoint);
  bool Replace(std::string token,
               std::chrono::steady_clock::time_point expires_at);
  void Clear();
  std::optional<std::string> CachedToken(
      const std::string& endpoint) const override;

 private:
  const std::string endpoint_;
  mutable std::mutex mutex_;
  std::optional<std::string> token_;
  std::chrono::steady_clock::time_point expires_at_{};
};

}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_TOKEN_CACHE_H_
