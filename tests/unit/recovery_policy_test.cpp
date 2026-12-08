// Copyright (c) 2026 rtc-rk-win contributors.
/** @file recovery_policy_test.cpp
 *  @brief Retry bounds and non-recoverable authorization/cleanup errors.
 */
#include "recovery_policy.h"
#include "test.h"
int main() {
  return TestMain([] {
    using rtc_client::frontend::RecoveryPolicy;
    CHECK(RecoveryPolicy::Transient(RTC_CLIENT_ERROR_NETWORK));
    CHECK(RecoveryPolicy::Transient(RTC_CLIENT_ERROR_TIMEOUT));
    for (unsigned error = 0; error <= RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT;
         ++error)
      if (error != RTC_CLIENT_ERROR_NETWORK &&
          error != RTC_CLIENT_ERROR_TIMEOUT)
        CHECK(!RecoveryPolicy::Transient(error));
    RecoveryPolicy minimum, maximum;
    for (unsigned attempt = 0; attempt < 5; ++attempt) {
      const auto delay = 500u << attempt;
      CHECK(minimum.Next(0)->count() == delay);
      CHECK(maximum.Next(200)->count() == delay * 12 / 10);
    }
    CHECK(minimum.attempt() == 5 && !minimum.Next(0));
    CHECK(!maximum.Next(0));
    const std::chrono::steady_clock::time_point start{};
    minimum.Running(start);
    minimum.Running(start + std::chrono::seconds(29));
    CHECK(!minimum.Next(0));
    minimum.Disconnected();
    minimum.Running(start + std::chrono::seconds(30));
    CHECK(!minimum.Next(0));  // A new brief connection is not stable recovery.
    minimum.Running(start + std::chrono::seconds(60));
    CHECK(minimum.attempt() == 0 && minimum.Next(0)->count() == 500);
  });
}
