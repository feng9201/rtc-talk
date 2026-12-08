// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_controller_test.cpp
 *  @brief Transaction, backpressure, stale completion and exit deadline tests.
 */

#include "rtc_client/application/session_controller.h"

#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <stdexcept>
#include <utility>
#include <variant>
#include <vector>

#include "rtc_client/application/session_contracts.h"
#include "rtc_client/domain/microphone_gate.h"
#include "test.h"

namespace app = rtc_client::application;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

namespace {
/** Explicit test port; never linked as a production network adapter. */
class ManualPort final : public app::SessionPort {
 public:
  bool Start(const app::SessionAction& action) override {
    actions_.push_back(action);
    if (on_start_) {
      on_start_(action);
    }
    return accept_;
  }
  void Cancel(app::ActionTicket ticket) noexcept override {
    cancelled_.push_back(ticket);
    if (on_cancel_) {
      on_cancel_(ticket);
    }
  }
  app::SessionAction last_action() const { return actions_.back(); }
  std::size_t action_count() const { return actions_.size(); }
  std::size_t cancel_count() const { return cancelled_.size(); }
  void set_accept(bool accept) { accept_ = accept; }
  void set_on_start(std::function<void(const app::SessionAction&)> callback) {
    on_start_ = std::move(callback);
  }
  void set_on_cancel(std::function<void(app::ActionTicket)> callback) {
    on_cancel_ = std::move(callback);
  }

 private:
  std::vector<app::SessionAction> actions_;
  std::vector<app::ActionTicket> cancelled_;
  std::function<void(const app::SessionAction&)> on_start_;
  std::function<void(app::ActionTicket)> on_cancel_;
  bool accept_ = true;
};

/** Fixture with deterministic time and real lock-free safety gate. */
class Fixture final {
 public:
  explicit Fixture(std::size_t capacity = 8) {
    app::SessionControllerOptions options;
    options.result_capacity = capacity;
    options.action_timeout = 100ms;
    options.shutdown_timeout = 250ms;
    controller_ = app::SessionController::Create(port_, gate_, options);
    CHECK(controller_);
  }
  app::SessionController& controller() { return *controller_; }
  ManualPort& port() { return port_; }
  rtc_client::MicrophoneGate& gate() { return *gate_; }
  app::Submission Submit(app::SessionCommand command) {
    return controller_->Submit(std::move(command), now_);
  }
  void Complete(app::ErrorCode error = app::ErrorCode::kNone) {
    CHECK(controller_->Complete(port_.last_action().ticket, error, now_));
  }
  void Advance(std::chrono::milliseconds elapsed) {
    now_ += elapsed;
    controller_->Tick(now_);
  }
  app::ControlTime now() const { return now_; }
  void Connect() {
    const auto accepted = Submit(app::Connect{"wss://example.test/talk/v1/ws"});
    CHECK(accepted.operation_id != 0);
    CHECK(controller_->snapshot().phase == app::SessionPhase::kConnecting);
    Complete();
    CHECK(controller_->snapshot().phase == app::SessionPhase::kReady);
  }
  void Join() {
    CHECK(Submit(app::JoinRoom{"rk-client", "RK"}).operation_id != 0);
    Complete();
    CHECK(controller_->snapshot().phase == app::SessionPhase::kJoined);
  }

 private:
  ManualPort port_;  // Outlives controller; all callbacks are fixture-owned.
  std::shared_ptr<rtc_client::MicrophoneGate> gate_ =
      std::make_shared<rtc_client::MicrophoneGate>();
  std::unique_ptr<app::SessionController> controller_;
  app::ControlTime now_{};
};

void CheckWorkflow() {
  Fixture fixture;
  auto& controller = fixture.controller();
  CHECK(fixture.Submit(app::JoinRoom{"rk-client", "RK"}).operation_id == 0);
  CHECK(fixture.Submit(app::Connect{""}).error ==
        app::ErrorCode::kInvalidArgument);
  CHECK(controller.TakeResults().empty());
  fixture.Connect();
  fixture.Join();
  CHECK(controller.snapshot().room_id == "rk-client");
  CHECK(fixture.Submit(app::LeaveRoom{}).operation_id != 0);
  CHECK(std::holds_alternative<app::LeaveSessionRoom>(
      fixture.port().last_action().payload));
  fixture.Complete();
  CHECK(controller.snapshot().room_id.empty());
  CHECK(controller.snapshot().phase == app::SessionPhase::kReady);
  const auto close = fixture.Submit(app::Disconnect{});
  CHECK(close.operation_id != 0);
  CHECK(std::holds_alternative<app::SendBye>(
      fixture.port().last_action().payload));
  fixture.Complete();
  CHECK(std::holds_alternative<app::CloseTransport>(
      fixture.port().last_action().payload));
  fixture.Complete();
  CHECK(controller.snapshot().phase == app::SessionPhase::kIdle);
  CHECK(controller.snapshot().transport_closed);
  const auto results = controller.TakeResults();
  CHECK(results.size() == 4);
  for (const auto& result : results) {
    CHECK(result.error == app::ErrorCode::kNone);
  }
  CHECK(results.back().operation_id == close.operation_id);
  CHECK(controller.TakeResults().empty());
}

void CheckShutdownDuringJoin() {
  Fixture fixture;
  auto& controller = fixture.controller();
  fixture.Connect();
  controller.TakeResults();
  const auto joining = fixture.Submit(app::JoinRoom{"rk-client", "RK"});
  const auto stale = fixture.port().last_action().ticket;
  const auto microphone_ticket = fixture.gate().BeginOpenRequest();
  CHECK(fixture.gate().OpenIfCurrent(microphone_ticket));
  const auto closing = fixture.Submit(app::Shutdown{});
  CHECK(closing.operation_id != 0);
  CHECK(!fixture.gate().is_open());
  CHECK(fixture.port().cancel_count() == 1);
  CHECK(!controller.Complete(stale, app::ErrorCode::kNone, fixture.now()));
  const auto leave = fixture.port().last_action();
  CHECK(std::get<app::LeaveSessionRoom>(leave.payload).room_id == "rk-client");
  const auto repeated = fixture.Submit(app::Shutdown{});
  CHECK(repeated.operation_id == closing.operation_id);
  CHECK(repeated.reused);
  CHECK(fixture.Submit(app::Connect{"x"}).error == app::ErrorCode::kStopped);
  fixture.Complete();
  CHECK(
      !controller.Complete(leave.ticket, app::ErrorCode::kNone, fixture.now()));
  fixture.Complete();
  fixture.Complete();
  CHECK(controller.snapshot().phase == app::SessionPhase::kStopped);
  CHECK(controller.snapshot().transport_closed);
  const auto results = controller.TakeResults();
  CHECK(results.size() == 2);
  CHECK(results[0].operation_id == joining.operation_id);
  CHECK(results[0].error == app::ErrorCode::kCancelled);
  CHECK(results[1].operation_id == closing.operation_id);
  CHECK(results[1].error == app::ErrorCode::kNone);
  CHECK(fixture.Submit(app::Shutdown{}).error == app::ErrorCode::kStopped);
}

void CheckBackpressure() {
  Fixture fixture(1);
  auto& controller = fixture.controller();
  fixture.Connect();  // Unread terminal result still owns the single slot.
  CHECK(fixture.Submit(app::JoinRoom{"rk-client", "RK"}).error ==
        app::ErrorCode::kCapacity);
  CHECK(fixture.Submit(app::Disconnect{}).error == app::ErrorCode::kCapacity);
  CHECK(fixture.Submit(app::Shutdown{}).operation_id != 0);
  fixture.Complete();  // bye
  fixture.Complete();  // close
  CHECK(controller.TakeResults().size() == 2);
  CHECK(controller.snapshot().phase == app::SessionPhase::kStopped);
}

void CheckLateSuccessAndTimeout() {
  Fixture fixture;
  auto& controller = fixture.controller();
  CHECK(fixture.Submit(app::Connect{"wss://example.test/talk/v1/ws"})
            .operation_id != 0);
  const auto stale = fixture.port().last_action();
  fixture.port().set_on_cancel([&controller,
                                &fixture](app::ActionTicket ticket) {
    CHECK(!controller.Complete(ticket, app::ErrorCode::kNone, fixture.now()));
  });
  CHECK(!controller.Complete(stale.ticket, app::ErrorCode::kNone,
                             fixture.now() + 100ms));
  fixture.Advance(100ms);
  CHECK(std::holds_alternative<app::CloseTransport>(
      fixture.port().last_action().payload));
  fixture.Complete();
  CHECK(controller.snapshot().phase == app::SessionPhase::kFailed);
  CHECK(controller.snapshot().transport_closed);
  const auto results = controller.TakeResults();
  CHECK(results.size() == 1);
  CHECK(results[0].error == app::ErrorCode::kTimeout);
  CHECK(
      !controller.Complete(stale.ticket, app::ErrorCode::kNone, fixture.now()));
}

void CheckTotalShutdownDeadline() {
  Fixture fixture;
  auto& controller = fixture.controller();
  fixture.Connect();
  fixture.Join();
  controller.TakeResults();
  CHECK(fixture.Submit(app::Shutdown{}).operation_id != 0);
  const auto leave = fixture.port().last_action();
  fixture.Advance(100ms);  // leave timeout -> bye
  const auto bye = fixture.port().last_action();
  CHECK(std::holds_alternative<app::SendBye>(bye.payload));
  fixture.Advance(100ms);  // bye timeout -> close
  const auto close = fixture.port().last_action();
  CHECK(std::holds_alternative<app::CloseTransport>(close.payload));
  CHECK(close.deadline == fixture.now() + 50ms);  // Not another full 100ms.
  fixture.Advance(50ms);
  CHECK(controller.snapshot().phase == app::SessionPhase::kFailed);
  CHECK(!controller.snapshot().transport_closed);
  CHECK(controller.snapshot().shutdown_requested);
  const auto results = controller.TakeResults();
  CHECK(results.size() == 1);
  CHECK(results[0].error == app::ErrorCode::kTimeout);
  CHECK(results[0].cleanup_error == app::ErrorCode::kTimeout);
  CHECK(
      !controller.Complete(close.ticket, app::ErrorCode::kNone, fixture.now()));
  CHECK(leave.ticket.step < bye.ticket.step);
  CHECK(bye.ticket.step < close.ticket.step);
}

void CheckFailureAndSynchronousCompletion() {
  Fixture fixture;
  auto& controller = fixture.controller();
  fixture.Connect();
  controller.TakeResults();
  CHECK(fixture.Submit(app::JoinRoom{"rk-client", "RK"}).operation_id != 0);
  fixture.Complete(app::ErrorCode::kUnauthorized);
  fixture.Complete();  // Cleanup leave of the uncertain candidate room.
  fixture.Complete();  // bye
  fixture.Complete(
      app::ErrorCode::kNetwork);  // Cannot pretend close succeeded.
  const auto failed = controller.TakeResults();
  CHECK(failed.size() == 1);
  CHECK(failed[0].error == app::ErrorCode::kUnauthorized);
  CHECK(failed[0].cleanup_error == app::ErrorCode::kNetwork);
  CHECK(fixture.Submit(app::Connect{"wss://example.test/talk/v1/ws"}).error ==
        app::ErrorCode::kInvalidState);

  Fixture synchronous;
  auto& sync_controller = synchronous.controller();
  synchronous.port().set_on_start(
      [&sync_controller, &synchronous](const app::SessionAction& action) {
        CHECK(sync_controller.Complete(action.ticket, app::ErrorCode::kNone,
                                       synchronous.now()));
      });
  CHECK(synchronous.Submit(app::Connect{"wss://example.test/talk/v1/ws"})
            .operation_id != 0);
  CHECK(sync_controller.snapshot().phase == app::SessionPhase::kReady);
  CHECK(synchronous.Submit(app::JoinRoom{"rk-client", "RK"}).operation_id != 0);
  CHECK(sync_controller.snapshot().phase == app::SessionPhase::kJoined);
  CHECK(synchronous.Submit(app::Shutdown{}).operation_id != 0);
  CHECK(sync_controller.snapshot().phase == app::SessionPhase::kStopped);
  CHECK(sync_controller.TakeResults().size() == 3);
}

void CheckRejectedPortAndUpgrade() {
  Fixture fixture;
  fixture.port().set_accept(false);
  const auto rejected =
      fixture.Submit(app::Connect{"wss://example.test/talk/v1/ws"});
  CHECK(rejected.operation_id !=
        0);  // Accepted locally, terminal port failure.
  const auto results = fixture.controller().TakeResults();
  CHECK(results.size() == 1);
  CHECK(results[0].error == app::ErrorCode::kPortRejected);
  CHECK(!results[0].transport_closed);

  Fixture upgrade;
  upgrade.Connect();
  upgrade.controller().TakeResults();
  const auto disconnect = upgrade.Submit(app::Disconnect{});
  CHECK(upgrade.Submit(app::Shutdown{}).operation_id ==
        disconnect.operation_id);
  upgrade.Complete();
  upgrade.Complete();
  CHECK(upgrade.controller().snapshot().phase == app::SessionPhase::kStopped);
  CHECK(upgrade.controller().TakeResults().size() == 1);
}

void CheckRepeatedCyclesAndConfiguration() {
  ManualPort port;
  auto gate = std::make_shared<rtc_client::MicrophoneGate>();
  app::SessionControllerOptions invalid;
  invalid.result_capacity = 0;
  CHECK(!app::SessionController::Create(port, gate, invalid));
  invalid.result_capacity = 1;
  invalid.action_timeout = 61s;
  CHECK(!app::SessionController::Create(port, gate, invalid));
  CHECK(!app::SessionController::Create(port, nullptr));

  Fixture fixture;
  auto& controller = fixture.controller();
  app::OperationId previous = 0;
  app::ActionTicket old_ticket;
  std::uint64_t revision = controller.snapshot().revision;
  for (int cycle = 0; cycle < 100; ++cycle) {
    CHECK(fixture.Submit(app::Connect{"wss://example.test/talk/v1/ws"})
              .operation_id != 0);
    CHECK(!controller.Complete({}, app::ErrorCode::kNone, fixture.now()));
    CHECK(
        !controller.Complete(old_ticket, app::ErrorCode::kNone, fixture.now()));
    old_ticket = fixture.port().last_action().ticket;
    fixture.Complete();
    fixture.Join();
    CHECK(fixture.Submit(app::Disconnect{}).operation_id != 0);
    fixture.Complete();  // leave
    CHECK(controller.snapshot().room_id.empty());
    fixture.Complete();  // bye
    fixture.Complete();  // close
    const auto results = controller.TakeResults();
    CHECK(results.size() == 3);
    for (const auto& result : results) {
      CHECK(result.operation_id > previous);
      CHECK(result.error == app::ErrorCode::kNone);
      previous = result.operation_id;
    }
    CHECK(controller.snapshot().phase == app::SessionPhase::kIdle);
    CHECK(controller.snapshot().transport_closed);
    CHECK(controller.snapshot().revision > revision);
    revision = controller.snapshot().revision;
  }
}
}  // namespace

int main() {
  return TestMain([] {
    CheckWorkflow();
    CheckShutdownDuringJoin();
    CheckBackpressure();
    CheckLateSuccessAndTimeout();
    CheckTotalShutdownDeadline();
    CheckFailureAndSynchronousCompletion();
    CheckRejectedPortAndUpgrade();
    CheckRepeatedCyclesAndConfiguration();
    Fixture disconnected;
    disconnected.Connect();
    disconnected.controller().TakeResults();
    const auto generation = disconnected.controller().snapshot().generation;
    CHECK(!disconnected.controller().TransportClosed(generation + 1,
                                                     app::ErrorCode::kNetwork));
    CHECK(disconnected.controller().TransportClosed(generation,
                                                    app::ErrorCode::kNetwork));
    CHECK(disconnected.controller().snapshot().phase ==
          app::SessionPhase::kFailed);
    CHECK(disconnected.controller().snapshot().transport_closed);
    CHECK(disconnected.controller().TakeResults().empty());
    Fixture exceptional;
    exceptional.port().set_on_start([](const app::SessionAction&) {
      throw std::runtime_error("adversarial dependency exception");
    });
    CHECK(exceptional.Submit(app::Connect{"wss://example.test/talk/v1/ws"})
              .operation_id != 0);
    const auto results = exceptional.controller().TakeResults();
    CHECK(results.size() == 1);
    CHECK(results[0].error == app::ErrorCode::kInternal);
    CHECK(results[0].cleanup_error == app::ErrorCode::kInternal);
    CHECK(!results[0].transport_closed);
  });
}
