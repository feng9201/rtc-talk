// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file session.cpp
 * @brief Validated session transitions with generation/revision protection.
 */

#include "rtc_client/domain/session.h"

#include <cstdint>
#include <limits>
#include <optional>

namespace rtc_client {

std::optional<SessionStamp> SessionLifecycle::Complete(
    SessionStamp expected, SessionEvent event) noexcept {
  if (!Accepts(expected)) {
    return std::nullopt;
  }
  return Apply(event);
}

std::optional<SessionStamp> SessionLifecycle::Apply(
    SessionEvent event) noexcept {
  using S = SessionState;
  using E = SessionEvent;
  if (state_ == S::kStopped) {
    return std::nullopt;
  }
  auto next = state_;
  bool bump_generation = false;
  bool room = has_room_;
  bool resuming = resuming_;
  switch (event) {
    case E::kConnect:
      if (state_ != S::kIdle && state_ != S::kFailed) {
        return std::nullopt;
      }
      next = S::kConnecting;
      bump_generation = true;
      room = false;
      resuming = false;
      break;
    case E::kTransportOpen:
      if (state_ != S::kConnecting && state_ != S::kRecovering) {
        return std::nullopt;
      }
      next = S::kAuthenticating;
      break;
    case E::kHelloNew:
    case E::kHelloResumed:
      if (state_ != S::kAuthenticating) {
        return std::nullopt;
      }
      if (event == E::kHelloResumed && !resuming) {
        return std::nullopt;
      }
      room = event == E::kHelloResumed && resuming && room;
      next = room ? S::kJoined : S::kReady;
      resuming = false;
      break;
    case E::kJoin:
      if (state_ != S::kReady) {
        return std::nullopt;
      }
      next = S::kJoining;
      break;
    case E::kJoinOk:
    case E::kJoinFailed:
      if (state_ != S::kJoining) {
        return std::nullopt;
      }
      room = event == E::kJoinOk;
      next = room ? S::kJoined : S::kReady;
      break;
    case E::kLeave:
      if (state_ != S::kJoined) {
        return std::nullopt;
      }
      next = S::kLeaving;
      break;
    case E::kLeaveOk:
      if (state_ != S::kLeaving) {
        return std::nullopt;
      }
      next = S::kReady;
      room = false;
      break;
    case E::kNetworkLost:
      if (state_ == S::kIdle || state_ == S::kFailed ||
          state_ == S::kStopping || state_ == S::kRecovering) {
        return std::nullopt;
      }
      // A deliberate leave cannot turn into an implicit resumed room.
      if (state_ == S::kLeaving) {
        room = false;
      }
      next = S::kRecovering;
      bump_generation = true;
      resuming = true;
      break;
    case E::kResumeExpired:
      if (state_ != S::kRecovering &&
          !(state_ == S::kAuthenticating && resuming_)) {
        return std::nullopt;
      }
      [[fallthrough]];
    case E::kTerminalFailure:
      if (state_ == S::kStopping) {
        return std::nullopt;
      }
      next = S::kFailed;
      bump_generation = true;
      room = false;
      resuming = false;
      break;
    case E::kDisconnect:
      if (state_ == S::kStopping || state_ == S::kIdle) {
        return std::nullopt;
      }
      next = S::kIdle;
      bump_generation = true;
      room = false;
      resuming = false;
      break;
    case E::kStop:
      if (state_ == S::kStopping) {
        return std::nullopt;
      }
      next = S::kStopping;
      bump_generation = true;
      room = false;
      resuming = false;
      break;
    case E::kStopped:
      if (state_ != S::kStopping) {
        return std::nullopt;
      }
      next = S::kStopped;
      break;
    default:
      return std::nullopt;
  }
  // Never permit wrap-around to validate an ancient asynchronous callback.
  const auto max = std::numeric_limits<std::uint64_t>::max();
  if (stamp_.revision == max || (bump_generation && stamp_.generation == max)) {
    return std::nullopt;
  }
  ++stamp_.revision;
  if (bump_generation) {
    ++stamp_.generation;
  }
  state_ = next;
  has_room_ = room;
  resuming_ = resuming;
  return stamp_;
}

}  // namespace rtc_client
