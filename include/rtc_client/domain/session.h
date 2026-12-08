// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file session.h
 * @brief Pure session lifecycle states, events and asynchronous stamps.
 */

#ifndef RTC_RK_CLIENT_DOMAIN_SESSION_H_
#define RTC_RK_CLIENT_DOMAIN_SESSION_H_

#include <cstdint>
#include <optional>

namespace rtc_client {

enum class SessionState {
  kIdle,
  kConnecting,
  kAuthenticating,
  kReady,
  kJoining,
  kJoined,
  kLeaving,
  kRecovering,
  kFailed,
  kStopping,
  kStopped
};
enum class SessionEvent {
  kConnect,
  kTransportOpen,
  kHelloNew,
  kHelloResumed,
  kJoin,
  kJoinOk,
  kJoinFailed,
  kLeave,
  kLeaveOk,
  kNetworkLost,
  kResumeExpired,
  kTerminalFailure,
  kDisconnect,
  kStop,
  kStopped
};

struct SessionStamp {
  std::uint64_t generation{};
  std::uint64_t revision{};
};

inline bool operator==(SessionStamp left, SessionStamp right) noexcept {
  return left.generation == right.generation && left.revision == right.revision;
}

// Single control-executor confinement. Controllers schedule deadlines and
// invoke this pure state machine; no transport, timer or media side effects
// here. Every asynchronous transition carries BOTH generation and operation
// revision.
class SessionLifecycle final {
 public:
  SessionLifecycle() = default;
  SessionLifecycle(const SessionLifecycle&) = default;
  SessionLifecycle& operator=(const SessionLifecycle&) = default;
  SessionLifecycle(SessionLifecycle&&) = default;
  SessionLifecycle& operator=(SessionLifecycle&&) = default;
  SessionState state() const noexcept { return state_; }
  SessionStamp stamp() const noexcept { return stamp_; }
  bool has_room() const noexcept { return has_room_; }
  bool Accepts(SessionStamp stamp) const noexcept { return stamp == stamp_; }

  std::optional<SessionStamp> Apply(SessionEvent event) noexcept;
  std::optional<SessionStamp> Complete(SessionStamp expected,
                                       SessionEvent event) noexcept;

 private:
  SessionState state_{SessionState::kIdle};
  SessionStamp stamp_{};
  bool has_room_{false};
  bool resuming_{false};
};

}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_DOMAIN_SESSION_H_
