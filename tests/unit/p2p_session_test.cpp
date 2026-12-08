// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_session_test.cpp
 *  @brief Role/order/session replay, early ICE limits and deterministic
 * timeout.
 */
#include "rtc_client/application/p2p_session.h"
#include <string>
#include <thread>
#include <utility>
#include "test.h"
namespace app = rtc_client::application;
namespace media = rtc_client::media;
namespace {
void CheckWireBounds() {
  CHECK(media::ValidPeerSdp(std::string(65536, 'x')));
  CHECK(!media::ValidPeerSdp(std::string(65537, 'x')));
  CHECK(!media::ValidPeerSdp(std::string("v=0\0junk", 8)));
  CHECK(!media::ValidPeerSdp(""));
  CHECK(media::ValidPeerCandidate({std::string(2000, 'x'), "0", 0}));
  CHECK(!media::ValidPeerCandidate({std::string(2001, 'x'), "0", 0}));
  CHECK(!media::ValidPeerCandidate({"candidate\r\nsecret", "0", 0}));
  CHECK(!media::ValidPeerCandidate({"candidate", "", -1}));
  CHECK(media::ValidPeerCandidate({"", "", -1}));
  CHECK(media::ValidPeerCandidate({"candidate", "0", -1}));
  CHECK(media::ValidPeerCandidate({"candidate", "", 0}));
  media::PeerEventQueue queue;
  auto publish = [&queue](int start) {
    for (int index = start; index < start + 64; ++index) {
      media::PeerEvent event;
      event.candidate = {std::to_string(index), "0", 0};
      CHECK(queue.Push(std::move(event)));
    }
  };
  std::thread first([&] { publish(0); }), second([&] { publish(64); });
  first.join();
  second.join();
  const auto complete = queue.Take();
  CHECK(complete.events.size() == 128 && !complete.overflow);
  CHECK(queue.Take().events.empty());
  for (int index = 0; index < 128; ++index) {
    CHECK(queue.Push({}));
  }
  CHECK(!queue.Push({}));
  CHECK(queue.Take().overflow && queue.Take().overflow);
  CHECK(!queue.Push({}));
}
void CheckRolesAndReplay() {
  const app::P2pSession::Time now{};
  app::P2pSession session;
  CHECK(!session.Begin({0, "s", "peer", app::P2pRole::kOfferer}, now));
  auto first =
      session.Begin({1, "session-a", "peer", app::P2pRole::kAnswerer}, now);
  CHECK(first && session.phase() == app::P2pPhase::kAwaitOffer);
  CHECK(!session.RemoteSdp(*first, "other-peer", true, "sdp"));
  CHECK(!session.RemoteSdp(*first, "peer", false, "sdp"));
  CHECK(session.RemoteCandidate(*first, "peer", {"early", "0", 0}));
  CHECK(!session.TakeCandidate(*first));
  CHECK(!session.LocalOfferReady(*first, "sdp"));
  CHECK(session.RemoteSdp(*first, "peer", true, "sdp"));
  CHECK(!session.RemoteSdp(*first, "peer", true, "duplicate"));
  CHECK(session.RemoteApplied(*first));
  CHECK(session.TakeCandidate(*first)->candidate == "early");
  CHECK(!session.Connected(*first, media::PeerIcePath::kUnknown, now));
  CHECK(session.Connected(*first, media::PeerIcePath::kHost, now));
  CHECK(!session.Tick(now + std::chrono::minutes(5)));
  CHECK(session.Connected(*first, media::PeerIcePath::kRelay,
                          now + std::chrono::minutes(5)));
  CHECK(session.path() == media::PeerIcePath::kRelay);
  auto second =
      session.Begin({1, "session-b", "peer", app::P2pRole::kOfferer}, now);
  CHECK(second && !session.Matches(*first));
  CHECK(!session.Close(*first));
  CHECK(!session.RemoteCandidate(*first, "peer", {"late", "0", 0}));
  CHECK(!session.RemoteSdp(*second, "peer", false, "too-early"));
  CHECK(session.LocalOfferReady(*second, "offer"));
  CHECK(session.RemoteSdp(*second, "peer", false, "answer"));
  CHECK(session.RemoteApplied(*second));
  CHECK(session.Close(*second));
  CHECK(!session.RemoteApplied(*second));
  CHECK(!session.Begin({1, "session-a", "peer"}, now));
  CHECK(!session.Begin({1, "session-b", "peer"}, now));
  auto reconnect = session.Begin({2, "session-a", "peer"}, now);
  CHECK(reconnect && !session.Matches(*second));
  CHECK(!session.Begin({1, "new-but-old-generation", "peer"}, now));
}
void CheckBoundsAndDeadline() {
  const app::P2pSession::Time now{};
  app::P2pSession session;
  auto key = session.Begin({1, "s", "peer"}, now);
  CHECK(key);
  for (int index = 0; index < 100; ++index) {
    CHECK(!session.RemoteCandidate(*key, "wrong", {"x", "0", 0}));
    CHECK(session.RemoteCandidate(*key, "peer", {"x", "0", 0}));
  }
  CHECK(!session.LocalCandidate(*key, {"x", "0", 0}));
  CHECK(session.phase() == app::P2pPhase::kFailed &&
        !session.TakeCandidate(*key));
  key = session.Begin({1, "s2", "peer"}, now);
  CHECK(key && !session.Tick(now + std::chrono::seconds(9)));
  CHECK(session.Tick(now + std::chrono::seconds(10)));
  CHECK(!session.Tick(now + std::chrono::seconds(11)));
  key = session.Begin({1, "s3", "peer"}, now);
  CHECK(key && session.RemoteSdp(*key, "peer", true, "offer") &&
        session.RemoteApplied(*key));
  CHECK(!session.Connected(*key, media::PeerIcePath::kHost,
                           now + std::chrono::seconds(10)));
  CHECK(session.phase() == app::P2pPhase::kFailed);
  key = session.Begin({1, "s4", "peer"}, now);
  CHECK(key && session.RemoteSdp(*key, "peer", true, "offer") &&
        session.RemoteApplied(*key));
  CHECK(session.Connected(*key, media::PeerIcePath::kHost, now));
  CHECK(session.Disconnected(*key, now + std::chrono::minutes(1)));
  CHECK(session.Tick(now + std::chrono::minutes(1) + std::chrono::seconds(10)));
  for (int index = 4; index < 64; ++index) {
    CHECK(session.Begin({1, "history-" + std::to_string(index), "peer"}, now));
  }
  CHECK(!session.Begin({1, "history-overflow", "peer"}, now));
  CHECK(session.Begin({2, "history-overflow", "peer"}, now));
}
}  // namespace
int main() {
  return TestMain([] {
    CheckWireBounds();
    CheckRolesAndReplay();
    CheckBoundsAndDeadline();
  });
}
