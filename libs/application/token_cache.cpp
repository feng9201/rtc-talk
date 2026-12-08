// Copyright (c) 2026 rtc-rk-win contributors.
/** @file token_cache.cpp
 *  @brief Cached credentials without network, persistence or logging.
 */
#include "rtc_client/application/token_cache.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <optional>
#include <string>
#include <utility>

namespace rtc_client::application {

TokenCache::TokenCache(std::string endpoint) : endpoint_(std::move(endpoint)) {}

bool TokenCache::Replace(std::string token,
                         std::chrono::steady_clock::time_point expires_at) {
  if (endpoint_.empty() || token.empty() || token.size() > 8192 ||
      expires_at <= std::chrono::steady_clock::now() ||
      !std::all_of(token.begin(), token.end(), [](unsigned char character) {
        return character >= 0x21 && character <= 0x7e;
      })) {
    return false;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  token_ = std::move(token);
  expires_at_ = expires_at;
  return true;
}

void TokenCache::Clear() {
  std::lock_guard<std::mutex> lock(mutex_);
  token_.reset();
  expires_at_ = {};
}

std::optional<std::string> TokenCache::CachedToken(
    const std::string& endpoint) const {
  if (endpoint != endpoint_) {
    return std::nullopt;
  }
  std::lock_guard<std::mutex> lock(mutex_);
  return std::chrono::steady_clock::now() < expires_at_ ? token_ : std::nullopt;
}

}  // namespace rtc_client::application
