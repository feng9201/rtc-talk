// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file microphone_gate.h
 * @brief Lock-free microphone authorization gate and revocable tickets.
 */

#ifndef RTC_RK_CLIENT_DOMAIN_MICROPHONE_GATE_H_
#define RTC_RK_CLIENT_DOMAIN_MICROPHONE_GATE_H_

#include <atomic>
#include <cstdint>
#include <limits>

namespace rtc_client {

// The control plane checks authorization, device and room policy before
// opening. A ticket is invalidated by EVERY stop/revoke, even if already muted.
// The audio callback only reads is_open(); it never waits for a controller or a
// mutex.
class MicrophoneGate final {
 public:
  using Ticket = std::uint64_t;
  MicrophoneGate() = default;
  MicrophoneGate(const MicrophoneGate&) = delete;
  MicrophoneGate& operator=(const MicrophoneGate&) = delete;
  MicrophoneGate(MicrophoneGate&&) = delete;
  MicrophoneGate& operator=(MicrophoneGate&&) = delete;
  static_assert(std::atomic<Ticket>::is_always_lock_free,
                "Microphone safety gate requires lock-free 64-bit atomics");

  Ticket Close() noexcept {
    auto old = state_.load(std::memory_order_acquire);
    for (;;) {
      const auto base = old & ~Ticket{1};
      // Saturation is permanently closed; never wrap into a valid old ticket.
      const auto next = base >= kTerminal - 2 ? kTerminal : base + 2;
      if (state_.compare_exchange_weak(old, next, std::memory_order_acq_rel,
                                       std::memory_order_acquire)) {
        return next;
      }
    }
  }

  Ticket BeginOpenRequest() noexcept { return Close(); }

  bool OpenIfCurrent(Ticket ticket) noexcept {
    if ((ticket & 1) || ticket == 0 || ticket == kTerminal) {
      return false;
    }
    return state_.compare_exchange_strong(ticket, ticket | 1,
                                          std::memory_order_acq_rel,
                                          std::memory_order_acquire);
  }

  bool is_open() const noexcept {
    return (state_.load(std::memory_order_acquire) & 1) != 0;
  }

 private:
  static constexpr Ticket kTerminal = std::numeric_limits<Ticket>::max() - 1;
  std::atomic<Ticket> state_{0};
};

}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_DOMAIN_MICROPHONE_GATE_H_
