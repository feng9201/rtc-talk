// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_contracts.h
 *  @brief Strongly typed session commands, actions, snapshots and results.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_SESSION_CONTRACTS_H_
#define RTC_RK_CLIENT_APPLICATION_SESSION_CONTRACTS_H_

#include <chrono>
#include <cstdint>
#include <string>
#include <variant>

namespace rtc_client::application {

using OperationId = std::uint64_t;
using ControlTime = std::chrono::steady_clock::time_point;

enum class ErrorCode {
  kNone,
  kInvalidArgument,
  kInvalidState,
  kBusy,
  kCapacity,
  kStopped,
  kPortRejected,
  kNetwork,
  kUnauthorized,
  kTimeout,
  kCancelled,
  kInternal,
  kConfiguration,
  kProtocol,
  kTls,
  kForbidden,
  kMediaModeConflict
};

struct Connect {
  std::string endpoint;
};
struct JoinRoom {
  std::string room_id;
  std::string display;
};
struct LeaveRoom {};
struct Disconnect {};
struct Shutdown {};
struct SetOutputGain {
  double gain = 0.25;
};
using SessionCommand = std::variant<Connect, JoinRoom, LeaveRoom, Disconnect,
                                    Shutdown, SetOutputGain>;

enum class CommandKind {
  kConnect,
  kJoin,
  kLeave,
  kDisconnect,
  kShutdown,
  kSetOutputGain
};
enum class SessionPhase {
  kIdle,
  kConnecting,
  kReady,
  kJoining,
  kJoined,
  kLeaving,
  kClosing,
  kStopped,
  kFailed
};

struct Submission {
  OperationId operation_id =
      0;  // Zero means rejected; no terminal event follows.
  ErrorCode error = ErrorCode::kNone;
  bool reused = false;  // Existing close transaction, not a second operation.
};

struct ActionTicket {
  OperationId operation_id = 0;
  std::uint64_t generation = 0;
  std::uint64_t step = 0;
};

inline bool operator==(ActionTicket left, ActionTicket right) noexcept {
  return left.operation_id == right.operation_id &&
         left.generation == right.generation && left.step == right.step;
}

struct LeaveSessionRoom {
  std::string room_id;
};
struct SendBye {};
struct CloseTransport {};
using SessionActionPayload =
    std::variant<Connect, JoinRoom, LeaveSessionRoom, SendBye, CloseTransport,
                 SetOutputGain>;

struct SessionAction {
  ActionTicket ticket;
  ControlTime deadline;
  SessionActionPayload payload;
};

struct OperationCompleted {
  OperationId operation_id = 0;
  CommandKind command = CommandKind::kConnect;
  ErrorCode error = ErrorCode::kNone;
  ErrorCode cleanup_error = ErrorCode::kNone;
  std::uint64_t generation = 0;
  bool transport_closed = false;
};

struct SessionSnapshot {
  std::uint64_t revision = 0;
  std::uint64_t generation = 0;
  SessionPhase phase = SessionPhase::kIdle;
  std::string room_id;  // Confirmed room only, never a pending join candidate.
  OperationId active_operation = 0;
  ErrorCode last_error = ErrorCode::kNone;
  ErrorCode cleanup_error = ErrorCode::kNone;
  bool transport_closed = true;
  bool shutdown_requested = false;
};

/**
 * Nonblocking port, owned by the composition root and outliving the controller.
 * Connect completes only after transport AND authentication are ready. Close
 * completes successfully only when transport callbacks/resources are quiescent.
 * Cancel invalidates work but is not evidence that resources have been
 * released.
 */
class SessionPort {
 public:
  SessionPort() = default;
  virtual ~SessionPort() = default;
  SessionPort(const SessionPort&) = delete;
  SessionPort& operator=(const SessionPort&) = delete;
  SessionPort(SessionPort&&) = delete;
  SessionPort& operator=(SessionPort&&) = delete;
  virtual bool Start(const SessionAction& action) = 0;
  virtual void Cancel(ActionTicket ticket) noexcept = 0;
};

}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_SESSION_CONTRACTS_H_
