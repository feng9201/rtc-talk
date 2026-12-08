// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file operations.h
 * @brief Bounded pending operations and deadline-based recovery backoff.
 */

#ifndef RTC_RK_CLIENT_DOMAIN_OPERATIONS_H_
#define RTC_RK_CLIENT_DOMAIN_OPERATIONS_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace rtc_client {

enum class OperationCode {
  kOk,
  kRejected,
  kTimeout,
  kCancelled,
  kTransportFailed
};
struct OperationResult {
  std::uint64_t id{}, generation{};
  std::string method;
  OperationCode code{OperationCode::kCancelled};
};

// Single control-executor confinement. Results are values, not callbacks:
// callers publish them AFTER registry mutation, preventing callback reentrancy
// from invalidating iterators. A completed/cancelled ID cannot complete twice.
class Operations final {
 public:
  using Clock = std::chrono::steady_clock;
  using Time = Clock::time_point;
  explicit Operations(std::size_t capacity, std::uint64_t generation = 1)
      : capacity_(capacity), generation_(generation) {}
  Operations(const Operations&) = delete;
  Operations& operator=(const Operations&) = delete;
  Operations(Operations&&) = delete;
  Operations& operator=(Operations&&) = delete;

  std::optional<std::uint64_t> Begin(std::string method, Time now,
                                     Time deadline);
  std::optional<OperationResult> Finish(std::uint64_t id,
                                        std::uint64_t generation, Time now,
                                        OperationCode result);
  std::vector<OperationResult> Expire(Time now);
  // No results are discarded. Caller must deliver these terminal results.
  std::vector<OperationResult> Advance(std::uint64_t generation,
                                       OperationCode reason);
  std::vector<OperationResult> Shutdown();
  std::size_t size() const noexcept { return pending_.size(); }
  std::uint64_t generation() const noexcept { return generation_; }

 private:
  struct Pending {
    std::string method;
    Time deadline;
  };
  std::vector<OperationResult> Drain(OperationCode);
  const std::size_t capacity_;
  std::uint64_t generation_;
  std::uint64_t next_id_{1};
  bool stopped_{false};
  std::map<std::uint64_t, Pending> pending_;
};

// Backoff input time and entropy are injected, so tests never sleep. Deadline
// is set once per recovery window; failed retries must NOT extend the TTL.
class RecoveryWindow final {
 public:
  using Time = Operations::Time;
  explicit RecoveryWindow(Time deadline) : deadline_(deadline) {}
  std::optional<std::chrono::milliseconds> NextDelay(
      Time now, std::uint32_t entropy) noexcept;
  void Cancel() noexcept { cancelled_ = true; }

 private:
  const Time deadline_;
  unsigned attempt_{0};
  bool cancelled_{false};
};

}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_DOMAIN_OPERATIONS_H_
