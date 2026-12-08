// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_controller.h
 *  @brief Control-executor-confined session transactions and bounded shutdown.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_SESSION_CONTROLLER_H_
#define RTC_RK_CLIENT_APPLICATION_SESSION_CONTROLLER_H_

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rtc_client/application/session_contracts.h"
#include "rtc_client/domain/microphone_gate.h"

namespace rtc_client::application {

struct SessionControllerOptions {
  std::size_t result_capacity = 64;
  std::chrono::milliseconds action_timeout{8000};
  std::chrono::milliseconds shutdown_timeout{12000};
};

/**
 * All methods run on one control executor. Ports never block the executor.
 * Snapshot/results are values, not callbacks, so consumers cannot reenter
 * during result publication. Drain results before destroying the composition
 * root. This controller does not own a thread, credentials or a networking
 * adapter.
 */
class SessionController final {
 public:
  static std::unique_ptr<SessionController> Create(
      SessionPort& port, std::shared_ptr<MicrophoneGate> gate,
      SessionControllerOptions options = {});
  ~SessionController();
  SessionController(const SessionController&) = delete;
  SessionController& operator=(const SessionController&) = delete;
  SessionController(SessionController&&) = delete;
  SessionController& operator=(SessionController&&) = delete;

  Submission Submit(SessionCommand command, ControlTime now);
  /** Returns false for stale, duplicate or already expired action tickets. */
  bool Complete(ActionTicket ticket, ErrorCode error, ControlTime now);
  void Tick(ControlTime now);
  /** Adapter proof of unexpected transport quiescence, not just a network hint.
   */
  bool TransportClosed(std::uint64_t generation, ErrorCode error);
  std::vector<OperationCompleted> TakeResults();
  SessionSnapshot snapshot() const { return snapshot_; }

 private:
  struct Active {
    OperationId id;
    CommandKind command;
    ActionTicket ticket;
    ControlTime deadline;
    ControlTime stop_deadline;
    ErrorCode error;
    bool closing;
    SessionPhase after_close;
    SessionActionPayload action;
  };

  SessionController(SessionPort& port, std::shared_ptr<MicrophoneGate> gate,
                    SessionControllerOptions options);
  ErrorCode Validate(const SessionCommand& command) const;
  Submission BeginClose(CommandKind kind, ControlTime now);
  void Start(SessionActionPayload payload, ControlTime now);
  void Advance(ErrorCode error, ControlTime now);
  void BeginCleanup(ErrorCode error, ControlTime now);
  void Finish(ErrorCode error);
  void Publish();

  SessionPort& port_;  // Non-owning; the composition root controls lifetime.
  const std::shared_ptr<MicrophoneGate> gate_;  // Immediate safety-mute path.
  const SessionControllerOptions options_;
  SessionSnapshot snapshot_;
  std::optional<Active> active_;            // At most one network transaction.
  std::deque<OperationCompleted> results_;  // Accepted slots remain reserved.
  std::string candidate_room_;  // Also cleaned if shutdown races room.join.
  OperationId next_id_ = 1;
  std::uint64_t next_step_ = 1;
  std::size_t normal_slots_ = 0;
  bool session_ready_ = false;
};

}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_SESSION_CONTROLLER_H_
