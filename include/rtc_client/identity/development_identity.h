// Copyright (c) 2026 rtc-rk-win contributors.
/** @file development_identity.h
 *  @brief Explicit /dev/token adapter, not a production identity protocol.
 */
#ifndef RTC_RK_CLIENT_IDENTITY_DEVELOPMENT_IDENTITY_H_
#define RTC_RK_CLIENT_IDENTITY_DEVELOPMENT_IDENTITY_H_

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>

#include "rtc_client/identity/credential.h"

namespace rtc_client::identity {

enum class IdentityError {
  kNone,
  kCancelled,
  kNetwork,
  kTls,
  kHttp,
  kResponse
};
struct IdentityResult {
  std::optional<Credential> credential;
  IdentityError error = IdentityError::kNone;
};

/**
 * Single composition-root owner: create before other threads and destroy after
 * Engine workers stop. Fetch from one serialized normal worker (or the owner),
 * never concurrently or from an Engine/audio thread. Cancellation is
 * nonblocking and exceptions become cancellation. TLS validation is mandatory;
 * plaintext needs explicit permission. Never logs request/response data or
 * decodes unverified JWT claims.
 */
class DevelopmentIdentity final {
 public:
  static std::unique_ptr<DevelopmentIdentity> Create();
  ~DevelopmentIdentity();
  DevelopmentIdentity(const DevelopmentIdentity&) = delete;
  DevelopmentIdentity& operator=(const DevelopmentIdentity&) = delete;
  DevelopmentIdentity(DevelopmentIdentity&&) = delete;
  DevelopmentIdentity& operator=(DevelopmentIdentity&&) = delete;
  IdentityResult Fetch(
      const std::string& endpoint, const std::string& ca_file,
      const std::string& uid, const std::string& room, bool allow_plaintext,
      const std::function<bool()>& cancelled,
      std::chrono::milliseconds budget = std::chrono::seconds(5));

 private:
  DevelopmentIdentity() = default;
};

}  // namespace rtc_client::identity
#endif  // RTC_RK_CLIENT_IDENTITY_DEVELOPMENT_IDENTITY_H_
