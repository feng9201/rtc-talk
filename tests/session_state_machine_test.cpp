#include "rtcwin/engine/session_state_machine.h"

#include <cstdint>
#include <iostream>
#include <string>

namespace {

using rtcwin::engine::EngineSessionSnapshot;
using rtcwin::engine::SessionMediaMode;
using rtcwin::engine::SessionPhase;
using rtcwin::engine::SessionStateMachine;

int failures = 0;

void Expect(bool condition, const char* message) {
  if (condition) return;
  ++failures;
  std::cerr << "FAIL: " << message << '\n';
}

}  // namespace

int main() {
  SessionStateMachine state;

  const std::uint64_t first = state.BeginConnect(101);
  Expect(first != 0, "first generation is zero");
  Expect(state.IsCurrent(first), "new generation is not current");
  std::uint64_t join_id = 0;
  Expect(!state.CompleteJoin(first, true, join_id) && state.JoinPending(first),
         "early completion consumed the join command");
  Expect(!state.MarkJoined(first, SessionMediaMode::Sfu, false),
         "joined accepted before hello");
  Expect(state.MarkSignalingReady(first), "hello transition failed");
  Expect(state.MarkJoiningRoom(first), "room join transition failed");
  Expect(!state.MediaModeName(SessionMediaMode::Unknown).empty(),
         "unknown mode has no name");
  Expect(state.MarkJoined(first, SessionMediaMode::P2p, false),
         "joined transition failed");
  Expect(state.CompleteJoin(first, true, join_id) && join_id == 101,
         "join completion lost the original command");
  Expect(!state.JoinPending(first) && state.TakeJoinCommand(first) == 0,
         "join command was returned twice");
  Expect(state.MarkReconnecting(first), "reconnecting transition failed");
  Expect(!state.media_ready(), "media stayed ready while reconnecting");
  Expect(state.MarkSignalingReady(first), "resume signaling transition failed");
  Expect(state.MarkResumed(first), "resume transition failed");
  Expect(state.media_ready(), "media did not return after resume");
  Expect(state.snapshot().phase == SessionPhase::Joined,
         "resume did not restore joined phase");

  EngineSessionSnapshot snapshot = state.snapshot();
  Expect(snapshot.phase == SessionPhase::Joined, "phase is not joined");
  Expect(snapshot.media_mode == SessionMediaMode::P2p,
         "media mode is not p2p");
  Expect(snapshot.media_enabled, "media is not enabled");
  Expect(state.media_ready(), "media_ready is false");
  Expect(state.MarkLeaving(first), "leave transition failed");
  Expect(!state.media_ready(), "media remained enabled while leaving");

  const std::uint64_t second = state.BeginConnect(202);
  Expect(second > first, "generation did not advance");
  Expect(!state.IsCurrent(first), "old generation remained current");
  Expect(state.IsCurrent(second), "new generation is not current");
  Expect(!state.MarkSignalingReady(first), "old generation transitioned");
  Expect(state.TakeJoinCommand(second) == 202,
         "new join command was not retained");

  Expect(state.MarkFailed(second), "failed transition failed");
  Expect(!state.IsCurrent(second), "failed generation is current");
  Expect(state.IsGeneration(second), "failed generation was lost");

  state.MarkDisconnected();
  Expect(!state.IsCurrent(second), "disconnected generation is current");
  Expect(!state.IsGeneration(second), "disconnect did not advance generation");
  Expect(state.snapshot().phase == SessionPhase::Disconnected,
         "phase is not disconnected");

  const auto forced = state.BeginConnect(303, true);
  Expect(state.snapshot().force_p2p, "forced P2P preference was lost");
  Expect(state.MarkSignalingReady(forced) && state.MarkJoiningRoom(forced),
         "forced P2P setup failed");
  Expect(!state.MarkJoined(forced, SessionMediaMode::Sfu, true),
         "forced P2P accepted an SFU room");
  Expect(state.MarkJoined(forced, SessionMediaMode::P2p, true),
         "forced P2P could not join P2P");
  Expect(!state.SetMediaMode(forced, SessionMediaMode::Sfu),
         "forced P2P silently fell back to SFU");
  state.BeginConnect(404);
  Expect(!state.snapshot().force_p2p, "next automatic join retained forced P2P");

  if (failures != 0) {
    std::cerr << failures << " state machine test(s) failed\n";
    return 1;
  }
  std::cout << "session_state_machine_test: PASS\n";
  return 0;
}
