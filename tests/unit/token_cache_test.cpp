// Copyright (c) 2026 rtc-rk-win contributors.
/** @file token_cache_test.cpp
 *  @brief Credential isolation, expiry, invalid refresh and concurrent access.
 */
#include "rtc_client/application/token_cache.h"

#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "test.h"

int main() {
  return TestMain([] {
    using Clock = std::chrono::steady_clock;
    const std::string endpoint = "wss://example.com/talk/v1/ws";
    rtc_client::application::TokenCache cache(endpoint);
    CHECK(!cache.CachedToken(endpoint));
    CHECK(cache.Replace("first", Clock::now() + std::chrono::hours(1)));
    CHECK(cache.CachedToken(endpoint) == "first");
    CHECK(!cache.CachedToken(endpoint + "/"));
    CHECK(!cache.CachedToken("wss://other.example/ws"));
    CHECK(!cache.Replace("expired", Clock::now() - std::chrono::seconds(1)));
    CHECK(
        !cache.Replace("bad\r\nheader", Clock::now() + std::chrono::hours(1)));
    CHECK(!cache.Replace(std::string(8193, 'x'),
                         Clock::now() + std::chrono::hours(1)));
    CHECK(cache.CachedToken(endpoint) == "first");
    std::vector<std::thread> readers;
    for (int index = 0; index < 4; ++index) {
      readers.emplace_back([&] {
        for (int iteration = 0; iteration < 1000; ++iteration) {
          const auto token = cache.CachedToken(endpoint);
          CHECK(!token || *token == "first" || *token == "second");
        }
      });
    }
    for (int iteration = 0; iteration < 1000; ++iteration) {
      cache.Clear();
      CHECK(cache.Replace("second", Clock::now() + std::chrono::hours(1)));
    }
    for (auto& reader : readers) {
      reader.join();
    }
    CHECK(cache.Replace("short", Clock::now() + std::chrono::milliseconds(5)));
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    CHECK(!cache.CachedToken(endpoint));
    cache.Clear();
    CHECK(!cache.CachedToken(endpoint));
  });
}
