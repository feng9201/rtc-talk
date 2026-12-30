// Copyright (c) 2026 rtc-rk-win contributors.
/** @file release_guard.h
 *  @brief Standalone process containment for a non-returning SDK destructor.
 */
#ifndef RTC_RK_CLIENT_CLIENT_GATEWAY_RELEASE_GUARD_H_
#define RTC_RK_CLIENT_CLIENT_GATEWAY_RELEASE_GUARD_H_
#include <poll.h>
#include <unistd.h>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <thread>
namespace rtc_client::client_gateway {
// Only explicit process owners may opt in. Never abandon a thread that still
// references a client, or signal successful cleanup before its join returns.
class ReleaseGuard final {
 public:
  explicit ReleaseGuard(std::chrono::milliseconds budget)
      : started_(Clock::now()), watcher_([this, budget] {
          std::unique_lock<std::mutex> lock(mutex_);
          if (!done_.wait_until(lock, started_ + budget,
                                [this] { return released_; })) {
            // Never wait for a stdio lock held by a stuck shutdown path.
            constexpr char message[] = "rtc.release.timeout exit=74\n";
            pollfd output{STDERR_FILENO, POLLOUT, 0};
            if (::poll(&output, 1, 0) == 1 && (output.revents & POLLOUT)) {
              const auto written =
                  ::write(STDERR_FILENO, message, sizeof(message) - 1);
              (void)written;
            }
            std::_Exit(74);
          }
        }) {}
  ~ReleaseGuard() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      released_ = true;
    }
    done_.notify_one();
    watcher_.join();
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - started_);
    std::fprintf(stderr, "rtc.release.complete elapsed_ms=%lld\n",
                 static_cast<long long>(elapsed.count()));
  }
  ReleaseGuard(const ReleaseGuard&) = delete;
  ReleaseGuard& operator=(const ReleaseGuard&) = delete;

 private:
  using Clock = std::chrono::steady_clock;
  const Clock::time_point started_;
  std::mutex mutex_;
  std::condition_variable done_;
  bool released_ = false;
  std::thread watcher_;
};
}  // namespace rtc_client::client_gateway
#endif  // RTC_RK_CLIENT_CLIENT_GATEWAY_RELEASE_GUARD_H_
