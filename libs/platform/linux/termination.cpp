// Copyright (c) 2026 rtc-rk-win contributors.
/** @file termination.cpp
 *  @brief Block inherited termination signals and consume through signalfd.
 */
#include "rtc_client/platform/termination.h"

#include <pthread.h>
#include <signal.h>
#include <sys/signalfd.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <exception>
#include <memory>

namespace rtc_client::platform {
namespace {
std::atomic<bool> source_claimed{false};
}  // namespace

std::unique_ptr<TerminationSource> TerminationSource::Create() {
  if (source_claimed.exchange(true)) {
    return nullptr;
  }
  sigset_t signals{};
  sigset_t previous{};
  if (sigemptyset(&signals) != 0 || sigaddset(&signals, SIGINT) != 0 ||
      sigaddset(&signals, SIGTERM) != 0 ||
      pthread_sigmask(SIG_BLOCK, &signals, &previous) != 0) {
    source_claimed.store(false);
    return nullptr;
  }
  const int descriptor = signalfd(-1, &signals, SFD_NONBLOCK | SFD_CLOEXEC);
  if (descriptor < 0) {
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    source_claimed.store(false);
    return nullptr;
  }
  try {
    return std::unique_ptr<TerminationSource>(
        new TerminationSource(descriptor, previous));
  } catch (...) {
    close(descriptor);
    pthread_sigmask(SIG_SETMASK, &previous, nullptr);
    source_claimed.store(false);
    return nullptr;
  }
}

TerminationSource::TerminationSource(int descriptor, sigset_t previous)
    : descriptor_(descriptor), previous_(previous), owner_(pthread_self()) {}

TerminationSource::~TerminationSource() {
  if (!pthread_equal(owner_, pthread_self())) {
    // Another thread cannot restore the creator's mask; lifetime violation.
    std::terminate();
  }
  close(descriptor_);
  pthread_sigmask(SIG_SETMASK, &previous_, nullptr);
  source_claimed.store(false);
}

TerminationState TerminationSource::Poll() noexcept {
  if (!pthread_equal(owner_, pthread_self())) {
    return TerminationState::kError;
  }
  for (;;) {
    signalfd_siginfo signal{};
    const auto bytes = read(descriptor_, &signal, sizeof(signal));
    if (bytes < 0 && errno == EINTR) {
      continue;
    }
    if (bytes < 0 && errno == EAGAIN) {
      return requested_ ? TerminationState::kRequested
                        : TerminationState::kNone;
    }
    if (bytes != sizeof(signal) ||
        (signal.ssi_signo != SIGINT && signal.ssi_signo != SIGTERM)) {
      return TerminationState::kError;
    }
    requested_ = true;
  }
}

}  // namespace rtc_client::platform
