// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_controller.cpp
 *  @brief Session transaction dispatch, stale-result guards and bounded exit.
 */

#include "rtc_client/application/session_controller.h"
#include <cmath>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "rtc_client/application/session_contracts.h"
#include "rtc_client/domain/microphone_gate.h"

namespace rtc_client::application {
namespace {
CommandKind Kind(const SessionCommand& command) {
  return std::visit(
      [](const auto& value) {
        using Type = std::decay_t<decltype(value)>;
        if constexpr (std::is_same_v<Type, Connect>) {
          return CommandKind::kConnect;
        } else if constexpr (std::is_same_v<Type, JoinRoom>) {
          return CommandKind::kJoin;
        } else if constexpr (std::is_same_v<Type, LeaveRoom>) {
          return CommandKind::kLeave;
        } else if constexpr (std::is_same_v<Type, Disconnect>) {
          return CommandKind::kDisconnect;
        } else if constexpr (std::is_same_v<Type, SetOutputGain>) {
          return CommandKind::kSetOutputGain;
        } else {
          return CommandKind::kShutdown;
        }
      },
      command);
}

bool ValidRoom(const std::string& room) {
  if (room.empty() || room.size() > 64) {
    return false;
  }
  for (unsigned char character : room) {
    if (!((character >= 'a' && character <= 'z') ||
          (character >= 'A' && character <= 'Z') ||
          (character >= '0' && character <= '9') || character == '-' ||
          character == '_' || character == '.')) {
      return false;
    }
  }
  return true;
}

ControlTime Deadline(ControlTime now, std::chrono::milliseconds timeout) {
  const auto duration =
      std::chrono::duration_cast<ControlTime::duration>(timeout);
  return now > ControlTime::max() - duration ? ControlTime::max()
                                             : now + duration;
}
}  // namespace

std::unique_ptr<SessionController> SessionController::Create(
    SessionPort& port, std::shared_ptr<MicrophoneGate> gate,
    SessionControllerOptions options) {
  const auto limit = std::chrono::seconds(60);
  if (!gate || options.result_capacity == 0 || options.result_capacity > 4096 ||
      options.action_timeout.count() <= 0 || options.action_timeout > limit ||
      options.shutdown_timeout.count() <= 0 ||
      options.shutdown_timeout > limit) {
    return nullptr;
  }
  return std::unique_ptr<SessionController>(
      new SessionController(port, std::move(gate), options));
}

SessionController::SessionController(SessionPort& port,
                                     std::shared_ptr<MicrophoneGate> gate,
                                     SessionControllerOptions options)
    : port_(port), gate_(std::move(gate)), options_(options) {
  gate_->Close();
}

SessionController::~SessionController() {
  gate_->Close();
}

ErrorCode SessionController::Validate(const SessionCommand& command) const {
  if (command.valueless_by_exception()) {
    return ErrorCode::kInvalidArgument;
  }
  if (const auto* connect = std::get_if<Connect>(&command)) {
    if (connect->endpoint.empty() || connect->endpoint.size() > 2048 ||
        connect->endpoint.find('\0') != std::string::npos) {
      return ErrorCode::kInvalidArgument;
    }
    if (!snapshot_.transport_closed ||
        (snapshot_.phase != SessionPhase::kIdle &&
         snapshot_.phase != SessionPhase::kFailed)) {
      return ErrorCode::kInvalidState;
    }
  } else if (const auto* join = std::get_if<JoinRoom>(&command)) {
    if (!ValidRoom(join->room_id) || join->display.size() > 64 ||
        join->display.find('\0') != std::string::npos) {
      return ErrorCode::kInvalidArgument;
    }
    if (snapshot_.phase != SessionPhase::kReady) {
      return ErrorCode::kInvalidState;
    }
  } else if (const auto* gain = std::get_if<SetOutputGain>(&command)) {
    if (!std::isfinite(gain->gain) || gain->gain < 0 || gain->gain > 1) {
      return ErrorCode::kInvalidArgument;
    }
    if (snapshot_.phase != SessionPhase::kJoined) {
      return ErrorCode::kInvalidState;
    }
  } else if (std::holds_alternative<LeaveRoom>(command) &&
             snapshot_.phase != SessionPhase::kJoined) {
    return ErrorCode::kInvalidState;
  }
  return ErrorCode::kNone;
}

Submission SessionController::Submit(SessionCommand command, ControlTime now) {
  if (command.valueless_by_exception()) {
    return {0, ErrorCode::kInvalidArgument};
  }
  const CommandKind kind = Kind(command);
  if (kind == CommandKind::kShutdown || kind == CommandKind::kDisconnect) {
    return BeginClose(kind, now);
  }
  if (snapshot_.shutdown_requested) {
    return {0, ErrorCode::kStopped};
  }
  if (active_) {
    return {0, ErrorCode::kBusy};
  }
  const ErrorCode error = Validate(command);
  if (error != ErrorCode::kNone) {
    return {0, error};
  }
  if (normal_slots_ >= options_.result_capacity) {
    return {0, ErrorCode::kCapacity};
  }
  if (next_id_ == 0 || next_step_ == 0 ||
      snapshot_.generation == std::numeric_limits<std::uint64_t>::max()) {
    return {0, ErrorCode::kInternal};
  }
  const OperationId id = next_id_++;
  ++normal_slots_;
  snapshot_.last_error = ErrorCode::kNone;
  snapshot_.cleanup_error = ErrorCode::kNone;
  active_ = Active{id,
                   kind,
                   {},
                   {},
                   {},
                   ErrorCode::kNone,
                   false,
                   SessionPhase::kFailed,
                   CloseTransport{}};
  if (auto* connect = std::get_if<Connect>(&command)) {
    ++snapshot_.generation;
    snapshot_.transport_closed = false;
    snapshot_.phase = SessionPhase::kConnecting;
    Start(std::move(*connect), now);
  } else if (auto* join = std::get_if<JoinRoom>(&command)) {
    candidate_room_ = join->room_id;
    snapshot_.phase = SessionPhase::kJoining;
    Start(std::move(*join), now);
  } else if (auto* gain = std::get_if<SetOutputGain>(&command)) {
    Start(*gain, now);
  } else {
    gate_->Close();
    snapshot_.phase = SessionPhase::kLeaving;
    Start(LeaveSessionRoom{snapshot_.room_id}, now);
  }
  return {id, ErrorCode::kNone};
}

Submission SessionController::BeginClose(CommandKind kind, ControlTime now) {
  gate_->Close();  // Never queue safety mute behind signaling or backpressure.
  if (active_ && active_->closing) {
    if (kind == CommandKind::kShutdown) {
      snapshot_.shutdown_requested = true;
      active_->after_close = SessionPhase::kStopped;
      Publish();
    }
    return {active_->id, ErrorCode::kNone, true};
  }
  if (snapshot_.shutdown_requested ||
      snapshot_.phase == SessionPhase::kStopped) {
    return {0, ErrorCode::kStopped};
  }
  if (kind == CommandKind::kDisconnect &&
      normal_slots_ >= options_.result_capacity) {
    return {0, ErrorCode::kCapacity};
  }
  if (next_id_ == 0 || next_step_ == 0 ||
      snapshot_.generation == std::numeric_limits<std::uint64_t>::max()) {
    return {0, ErrorCode::kInternal};
  }
  const std::optional<ActionTicket> old =
      active_ ? std::optional<ActionTicket>{active_->ticket} : std::nullopt;
  if (active_) {
    Finish(ErrorCode::kCancelled);
  }
  const OperationId id = next_id_++;
  if (kind == CommandKind::kShutdown) {
    snapshot_.shutdown_requested = true;
  } else {
    ++normal_slots_;
  }
  ++snapshot_.generation;
  snapshot_.phase = SessionPhase::kClosing;
  snapshot_.last_error = ErrorCode::kNone;
  snapshot_.cleanup_error = ErrorCode::kNone;
  active_ = Active{id,
                   kind,
                   {},
                   {},
                   Deadline(now, options_.shutdown_timeout),
                   ErrorCode::kNone,
                   true,
                   kind == CommandKind::kShutdown ? SessionPhase::kStopped
                                                  : SessionPhase::kIdle,
                   CloseTransport{}};
  Publish();
  if (old) {
    port_.Cancel(
        *old);  // Active ticket has already changed, even if reentrant.
  }
  if (!candidate_room_.empty()) {
    Start(LeaveSessionRoom{candidate_room_}, now);
  } else if (session_ready_) {
    Start(SendBye{}, now);
  } else {
    Start(CloseTransport{}, now);
  }
  return {id, ErrorCode::kNone};
}

void SessionController::Start(SessionActionPayload payload, ControlTime now) {
  if (active_->closing && now >= active_->stop_deadline) {
    payload = CloseTransport{};  // No new leave/bye after the total deadline.
  }
  if (next_step_ == 0) {
    snapshot_.phase = SessionPhase::kFailed;
    gate_->Close();
    Finish(ErrorCode::kInternal);
    return;
  }
  active_->action = std::move(payload);
  active_->ticket = {active_->id, snapshot_.generation, next_step_++};
  active_->deadline = Deadline(now, options_.action_timeout);
  if (active_->closing) {
    active_->deadline = std::min(active_->deadline, active_->stop_deadline);
  }
  Publish();
  const SessionAction action{active_->ticket, active_->deadline,
                             active_->action};
  bool accepted = false;
  try {
    accepted = port_.Start(action);
  } catch (...) {
    // A final port/dependency boundary, never a normal business error path.
    if (active_ && active_->ticket == action.ticket) {
      Advance(ErrorCode::kInternal, now);
    }
    return;
  }
  // Start may synchronously finish/preempt this transaction. Never retain a
  // reference into active_ across a port call or complete a newer action.
  if (active_ && active_->ticket == action.ticket) {
    if (!accepted) {
      Advance(ErrorCode::kPortRejected, now);
    } else if (now >= active_->deadline) {
      Tick(now);
    }
  }
}

bool SessionController::Complete(ActionTicket ticket, ErrorCode error,
                                 ControlTime now) {
  if (ticket.operation_id == 0 || ticket.generation == 0 || ticket.step == 0 ||
      !active_ || !(active_->ticket == ticket)) {
    return false;
  }
  if (now >= active_->deadline) {
    Tick(now);  // A late success cannot beat the monotonic deadline.
    return false;
  }
  Advance(error, now);
  return true;
}

void SessionController::Tick(ControlTime now) {
  if (!active_ || now < active_->deadline) {
    return;
  }
  const ActionTicket ticket = active_->ticket;
  active_->ticket.step = 0;  // Invalidate before Cancel can call back.
  port_.Cancel(ticket);
  if (active_ && active_->id == ticket.operation_id &&
      active_->ticket.step == 0) {
    Advance(ErrorCode::kTimeout, now);
  }
}

bool SessionController::TransportClosed(std::uint64_t generation,
                                        ErrorCode error) {
  if (active_ || generation != snapshot_.generation ||
      snapshot_.transport_closed) {
    return false;
  }
  gate_->Close();
  session_ready_ = false;
  candidate_room_.clear();
  snapshot_.room_id.clear();
  snapshot_.transport_closed = true;
  snapshot_.phase = SessionPhase::kFailed;
  snapshot_.last_error =
      error == ErrorCode::kNone ? ErrorCode::kNetwork : error;
  Publish();
  return true;
}

void SessionController::Advance(ErrorCode error, ControlTime now) {
  if (!active_->closing) {
    if (active_->command == CommandKind::kSetOutputGain &&
        (error == ErrorCode::kNone || error == ErrorCode::kInvalidArgument ||
         error == ErrorCode::kInvalidState ||
         error == ErrorCode::kConfiguration || error == ErrorCode::kBusy ||
         error == ErrorCode::kCapacity)) {
      Finish(error);
      return;
    }
    if (error != ErrorCode::kNone) {
      BeginCleanup(error, now);
      return;
    }
    if (active_->command == CommandKind::kConnect) {
      session_ready_ = true;
      snapshot_.phase = SessionPhase::kReady;
    } else if (active_->command == CommandKind::kJoin) {
      snapshot_.room_id = candidate_room_;
      snapshot_.phase = SessionPhase::kJoined;
    } else {
      candidate_room_.clear();
      snapshot_.room_id.clear();
      snapshot_.phase = SessionPhase::kReady;
    }
    Finish(ErrorCode::kNone);
    return;
  }
  if (active_->error == ErrorCode::kNone) {
    active_->error = error;
  }
  if (std::holds_alternative<LeaveSessionRoom>(active_->action)) {
    candidate_room_.clear();
    if (error == ErrorCode::kNone) {
      snapshot_.room_id.clear();
    }
    Start(SendBye{}, now);
  } else if (std::holds_alternative<SendBye>(active_->action)) {
    Start(CloseTransport{}, now);
  } else {
    snapshot_.transport_closed = error == ErrorCode::kNone;
    snapshot_.cleanup_error = error;
    session_ready_ = false;
    if (snapshot_.transport_closed) {
      candidate_room_.clear();
      snapshot_.room_id.clear();
    }
    snapshot_.phase = snapshot_.transport_closed ? active_->after_close
                                                 : SessionPhase::kFailed;
    Finish(active_->error);
  }
}

void SessionController::BeginCleanup(ErrorCode error, ControlTime now) {
  gate_->Close();
  active_->closing = true;
  active_->error = error;
  active_->stop_deadline = Deadline(now, options_.shutdown_timeout);
  active_->after_close = SessionPhase::kFailed;
  snapshot_.phase = SessionPhase::kClosing;
  if (!candidate_room_.empty()) {
    Start(LeaveSessionRoom{candidate_room_}, now);
  } else if (session_ready_) {
    Start(SendBye{}, now);
  } else {
    Start(CloseTransport{}, now);
  }
}

void SessionController::Finish(ErrorCode error) {
  results_.push_back({active_->id, active_->command, error,
                      snapshot_.cleanup_error, snapshot_.generation,
                      snapshot_.transport_closed});
  active_.reset();
  snapshot_.last_error = error;
  Publish();
}

void SessionController::Publish() {
  if (snapshot_.revision != std::numeric_limits<std::uint64_t>::max()) {
    ++snapshot_.revision;
  }
  snapshot_.active_operation = active_ ? active_->id : 0;
}

std::vector<OperationCompleted> SessionController::TakeResults() {
  std::vector<OperationCompleted> results(results_.begin(), results_.end());
  for (const auto& result : results) {
    if (result.command != CommandKind::kShutdown) {
      --normal_slots_;
    }
  }
  results_.clear();
  return results;
}

}  // namespace rtc_client::application
