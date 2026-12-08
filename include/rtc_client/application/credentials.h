// Copyright (c) 2026 rtc-rk-win contributors.
/** @file credentials.h
 *  @brief Endpoint-scoped cached credential provider; no invented auth service.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_CREDENTIALS_H_
#define RTC_RK_CLIENT_APPLICATION_CREDENTIALS_H_

#include <optional>
#include <string>

namespace rtc_client::application {

/**
 * Injected by the trusted composition root. Return a copied in-memory token
 * only for the authorized endpoint. No blocking I/O, logging, Engine
 * destruction or event-loop calls are allowed here. No token is stored in
 * public snapshots.
 */
class TokenProvider {
 public:
  TokenProvider() = default;
  virtual ~TokenProvider() = default;
  TokenProvider(const TokenProvider&) = delete;
  TokenProvider& operator=(const TokenProvider&) = delete;
  TokenProvider(TokenProvider&&) = delete;
  TokenProvider& operator=(TokenProvider&&) = delete;
  virtual std::optional<std::string> CachedToken(
      const std::string& endpoint) const = 0;
};

}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_CREDENTIALS_H_
