// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file session_test.cpp
 * @brief Regression tests for session behavior.
 */

#include "rtc_client/domain/session.h"

#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/domain/notifications.h"
#include "test.h"

using rtc_client::ExpectedRoomClosed;
using rtc_client::MicrophoneGate;
using rtc_client::SessionEvent;
using rtc_client::SessionLifecycle;
using rtc_client::SessionState;
using E = SessionEvent;
using S = SessionState;

static void Join(SessionLifecycle& s) {
  CHECK(s.Apply(E::kConnect));
  CHECK(s.state() == S::kConnecting);
  const auto transport = s.stamp();
  CHECK(s.Complete(transport, E::kTransportOpen));
  CHECK(s.state() == S::kAuthenticating);
  CHECK(!s.Complete(transport, E::kHelloNew));
  CHECK(s.Complete(s.stamp(), E::kHelloNew));
  CHECK(s.state() == S::kReady);
  CHECK(s.Apply(E::kJoin));
  CHECK(s.Complete(s.stamp(), E::kJoinOk));
  CHECK(s.state() == S::kJoined);
  CHECK(s.has_room());
}

int main() {
  return TestMain([] {
    MicrophoneGate gate;
    CHECK(!gate.is_open());
    CHECK(!gate.OpenIfCurrent(0));
    const auto requested = gate.BeginOpenRequest();
    CHECK(!gate.is_open());
    CHECK(gate.OpenIfCurrent(requested));
    CHECK(gate.is_open());
    CHECK(!gate.OpenIfCurrent(requested));
    gate.Close();
    CHECK(!gate.is_open());
    CHECK(!gate.OpenIfCurrent(requested));

    // Mute while an unmute RPC is pending. A late success MUST NOT reopen.
    const auto late = gate.BeginOpenRequest();
    gate.Close();
    CHECK(!gate.OpenIfCurrent(late));
    const auto next = gate.BeginOpenRequest();
    CHECK(!gate.OpenIfCurrent(late));
    CHECK(gate.OpenIfCurrent(next));
    gate.Close();
    gate.Close();
    CHECK(!gate.is_open());

    SessionLifecycle s;
    CHECK(s.state() == S::kIdle);
    CHECK(!s.has_room());
    CHECK(!s.Apply(E::kJoin));
    CHECK(!s.Apply(E::kTransportOpen));
    Join(s);
    const auto old = s.stamp();
    CHECK(!s.Apply(E::kConnect));
    CHECK(!s.Apply(E::kJoin));
    CHECK(s.Apply(E::kNetworkLost));
    CHECK(s.state() == S::kRecovering);
    CHECK(s.stamp().generation > old.generation);
    CHECK(!s.Complete(old, E::kLeave));
    CHECK(!s.Apply(E::kNetworkLost));
    CHECK(s.Apply(E::kTransportOpen));
    CHECK(s.Apply(E::kHelloResumed));
    CHECK(s.state() == S::kJoined);
    CHECK(s.has_room());

    // Recovery window expiry cannot silently rejoin a new session.
    CHECK(s.Apply(E::kNetworkLost));
    CHECK(s.Apply(E::kTransportOpen));
    CHECK(s.Apply(E::kHelloNew));
    CHECK(s.state() == S::kReady);
    CHECK(!s.has_room());
    CHECK(s.Apply(E::kJoin));
    auto attempt = s.stamp();
    CHECK(s.Apply(E::kJoinFailed));
    CHECK(s.Apply(E::kJoin));
    CHECK(!s.Complete(attempt, E::kJoinOk));
    CHECK(s.Complete(s.stamp(), E::kJoinOk));

    CHECK(s.Apply(E::kLeave));
    CHECK(ExpectedRoomClosed(s.state(), "empty"));
    CHECK(!ExpectedRoomClosed(s.state(), "hangup"));
    CHECK(!ExpectedRoomClosed(S::kJoined, "empty"));
    CHECK(!ExpectedRoomClosed(S::kReady, "empty"));
    CHECK(s.Apply(E::kNetworkLost));
    CHECK(!s.has_room());
    CHECK(s.Apply(E::kTransportOpen));
    CHECK(s.Apply(E::kHelloResumed));
    CHECK(s.state() == S::kReady);

    CHECK(s.Apply(E::kNetworkLost));
    attempt = s.stamp();
    CHECK(s.Apply(E::kResumeExpired));
    CHECK(s.state() == S::kFailed);
    CHECK(!s.has_room());
    CHECK(!s.Complete(attempt, E::kTransportOpen));
    CHECK(s.Apply(E::kConnect));
    CHECK(s.Apply(E::kTerminalFailure));
    CHECK(!s.Apply(E::kJoin));
    CHECK(s.Apply(E::kDisconnect));
    CHECK(s.state() == S::kIdle);
    CHECK(s.Apply(E::kStop));
    CHECK(!s.Apply(E::kConnect));
    CHECK(!s.Apply(E::kTerminalFailure));
    CHECK(s.Apply(E::kStopped));
    CHECK(!s.Apply(E::kConnect));
    CHECK(!s.Apply(E::kStop));

    SessionLifecycle initially_resumed;
    CHECK(initially_resumed.Apply(E::kConnect));
    CHECK(initially_resumed.Apply(E::kTransportOpen));
    CHECK(!initially_resumed.Apply(E::kHelloResumed));
    CHECK(initially_resumed.Apply(E::kHelloNew));

    // Exhaustive event sequences: unsupported kEvents must leave state/stamps
    // untouched, and old completions must never be accepted after a transition.
    constexpr E kEvents[] = {
        E::kConnect,      E::kTransportOpen, E::kHelloNew,
        E::kHelloResumed, E::kJoin,          E::kJoinOk,
        E::kJoinFailed,   E::kLeave,         E::kLeaveOk,
        E::kNetworkLost,  E::kResumeExpired, E::kTerminalFailure,
        E::kDisconnect,   E::kStop,          E::kStopped};
    for (auto a : kEvents) {
      for (auto b : kEvents) {
        for (auto c : kEvents) {
          SessionLifecycle m;
          for (auto e : {a, b, c}) {
            auto before = m.stamp();
            auto state = m.state();
            auto room = m.has_room();
            auto result = m.Apply(e);
            if (!result) {
              CHECK(m.stamp() == before);
              CHECK(m.state() == state);
              CHECK(m.has_room() == room);
            } else {
              CHECK(result->revision > before.revision);
              CHECK(!m.Complete(before, E::kStop));
            }
          }
        }
      }
    }
  });
}
