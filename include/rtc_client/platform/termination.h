// Copyright (c) 2026 rtc-rk-win contributors.
/** @file termination.h
 *  @brief Linux process termination source, usable by Qt or a poll loop.
 */
#ifndef RTC_RK_CLIENT_PLATFORM_TERMINATION_H_
#define RTC_RK_CLIENT_PLATFORM_TERMINATION_H_

#include <pthread.h>
#include <signal.h>

#include <memory>

namespace rtc_client::platform {

enum class TerminationState { kNone, kRequested, kError };

/**
 * Create on the main thread BEFORE Engine/Qt/other worker threads start, so
 * they inherit the blocked SIGINT/SIGTERM mask. Only one source per process.
 * Poll/native_handle support a normal-thread event loop, not a signal handler.
 * Poll latches a request; the application submits the usual API Shutdown.
 * Destroy on the creating thread AFTER all workers stop, at process teardown.
 * Restores the original mask; future pending signals may then terminate the
 * process normally. This source never installs a process-wide signal handler.
 */
class TerminationSource final {
 public:
  static std::unique_ptr<TerminationSource> Create();
  ~TerminationSource();
  TerminationSource(const TerminationSource&) = delete;
  TerminationSource& operator=(const TerminationSource&) = delete;
  TerminationSource(TerminationSource&&) = delete;
  TerminationSource& operator=(TerminationSource&&) = delete;

  int native_handle() const { return descriptor_; }
  TerminationState Poll() noexcept;

 private:
  TerminationSource(int descriptor, sigset_t previous);
  const int descriptor_;
  const sigset_t previous_;
  const pthread_t owner_;
  bool requested_ = false;
};

}  // namespace rtc_client::platform
#endif  // RTC_RK_CLIENT_PLATFORM_TERMINATION_H_
