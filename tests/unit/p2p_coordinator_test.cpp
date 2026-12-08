// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_coordinator_test.cpp
 *  @brief Room signaling across real bounded owner jobs, without media SDK.
 */
#include "p2p_coordinator.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <utility>
#include <vector>
#include "p2p_backend_fixture.h"
#include "test.h"
namespace app = rtc_client::application;
namespace media = rtc_client::media;
namespace engine = rtc_client::engine;
using Json = rtc_client::protocol::Json;
using Clock = std::chrono::steady_clock;
namespace {
using State = p2p_fixture::State;
using Backend = p2p_fixture::Backend;
media::ReceiveReply Wait(media::ReceiveWorker& worker, std::uint64_t id) {
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (Clock::now() < deadline) {
    auto replies = worker.TakeReplies();
    if (!replies.empty()) {
      CHECK(replies.size() == 1 && replies.front().job == id);
      return replies.front();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(false);
  return {};
}
void Run(bool offerer, bool early, bool fail_answer, bool overflow,
         bool backpressure, bool camera = true, bool screen = false) {
  auto state = std::make_shared<State>();
  state->fail_answer = fail_answer;
  state->overflow = overflow;
  auto worker = media::ReceiveWorker::Create(
      [state](const media::ReceiverOptions&, media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Backend>(state);
      },
      backpressure ? 1 : 4);
  CHECK(worker);
  media::ReceiverOptions options;
  options.output.identity = "explicit-output";
  auto initialized = worker->Initialize(3, options);
  CHECK(initialized && Wait(*worker, *initialized).active_path == 1);
  std::vector<std::pair<std::string, Json>> sent;
  std::unique_ptr<engine::P2pCoordinator> coordinator;
  coordinator = std::make_unique<engine::P2pCoordinator>(
      *worker, [&](const std::string& method, const Json& data) {
        sent.emplace_back(method, data);
        CHECK(data.at("session") == "negotiation");
        if (method != "p2p.state") {
          CHECK(data.at("to") == "remote");
        }
        if (method == "p2p.offer") {
          CHECK(data.at("sdp") == "local-offer");
          CHECK(coordinator->Notification("p2p.answer",
                                          {{"session", "negotiation"},
                                           {"from", "remote"},
                                           {"sdp", "remote-answer"}},
                                          Clock::now()));
        }
        if (method == "p2p.candidate" && data.at("candidate") == "") {
          CHECK(!data.contains("sdp_mline_index"));
        }
        return true;
      });
  coordinator->Arm(7, 3, "self", true, std::chrono::milliseconds(1000));
  coordinator->SetInitialPath(1);
  const Json candidate{{"session", "negotiation"},
                       {"from", "remote"},
                       {"candidate", "early-candidate"},
                       {"sdp_mid", "0"},
                       {"sdp_mline_index", 0}};
  const Json remote_offer{
      {"session", "negotiation"}, {"from", "remote"}, {"sdp", "remote-offer"}};
  if (early) {
    CHECK(coordinator->Notification("p2p.candidate", candidate, Clock::now()));
    CHECK(coordinator->Notification("p2p.offer", remote_offer, Clock::now()));
  }
  app::MembersSnapshot members;
  app::RoomMember peer{"remote", "Peer"};
  peer.camera = camera;
  peer.screen = screen;
  members.members = {peer};
  const Json assignment{{"p2p",
                         {{"session", "negotiation"},
                          {"peer", "remote"},
                          {"role", offerer ? "offerer" : "answerer"}}},
                        {"p2p_video", true}};
  CHECK(coordinator->Begin(assignment, members, Clock::now()));
  CHECK(coordinator->Begin(assignment, members,
                           Clock::now()));  // No second path or offer.
  CHECK(coordinator->Notification("p2p.close", {{"session", "old-session"}},
                                  Clock::now()));
  if (!early) {
    CHECK(coordinator->Notification("p2p.candidate", candidate, Clock::now()));
  }
  if (!offerer && !early) {
    CHECK(coordinator->Notification("p2p.offer", remote_offer, Clock::now()));
  }
  if (backpressure) {
    CHECK(
        worker->Inspect(3));  // Retain the reply slot until the loop drains it.
    coordinator->Tick(Clock::now());
    CHECK(coordinator->error() == app::ErrorCode::kNone);
  }
  bool retired = false;
  const auto deadline = Clock::now() + std::chrono::seconds(3);
  while (Clock::now() < deadline &&
         coordinator->error() == app::ErrorCode::kNone && !retired) {
    coordinator->Tick(Clock::now());
    for (auto reply : worker->TakeReplies()) {
      auto wrong = reply;
      wrong.generation = 2;
      CHECK(!coordinator->Reply(wrong, Clock::now()));
      wrong = reply;
      wrong.kind = media::ReceiveJobKind::kSetOutputGain;
      CHECK(!coordinator->Reply(wrong, Clock::now()));
      if (reply.kind != media::ReceiveJobKind::kPreparePath) {
        wrong = reply;
        wrong.path = 999;
        CHECK(!coordinator->Reply(wrong, Clock::now()));
      }
      const bool handled = coordinator->Reply(reply, Clock::now());
      CHECK(handled || reply.kind == media::ReceiveJobKind::kSnapshot);
      if (handled && reply.kind == media::ReceiveJobKind::kRetirePath) {
        retired = true;
      }
      CHECK(!coordinator->Reply(reply, Clock::now()));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  if (fail_answer || overflow) {
    CHECK(coordinator->error() != app::ErrorCode::kNone &&
          !coordinator->selected());
    CHECK(state->retired == 0);
  } else {
    CHECK(coordinator->selected() &&
          coordinator->error() == app::ErrorCode::kNone);
    CHECK(state->candidates == 1 && state->retired == 1);
    CHECK(state->routes.size() == 2 &&
          state->routes.front().source == media::RemoteSource::kCamera);
    CHECK(state->routes.front().producer_id == "p2p:negotiation:1");
    CHECK(state->routes.front().active == camera);
    CHECK(state->routes.back().source == media::RemoteSource::kScreen &&
          state->routes.back().active == screen);
    CHECK(state->routes.back().producer_id == "p2p:negotiation:2");
    bool connected = false;
    for (const auto& wire : sent) {
      if (wire.first == "p2p.state" && wire.second.at("state") == "connected") {
        CHECK(wire.second.at("path") == "host");
        connected = true;
      }
    }
    CHECK(connected);
    // A source change must not reach the backend before GUI opacity/blank ACK.
    members.members.front().screen = !screen;
    coordinator->MembersChanged(members, Clock::now());
    CHECK(coordinator->video_invalidated() && coordinator->needs_video_blank());
    for (int i = 0; i < 3; ++i) {
      coordinator->Tick(Clock::now());
      for (const auto& reply : worker->TakeReplies()) {
        CHECK(coordinator->Reply(reply, Clock::now()));
      }
    }
    CHECK(state->updates == 0);
    coordinator->VideoBlanked();
    int updates = 0;
    const auto route_deadline = Clock::now() + std::chrono::seconds(2);
    while (Clock::now() < route_deadline && updates < 2) {
      coordinator->Tick(Clock::now());
      for (const auto& reply : worker->TakeReplies()) {
        if (reply.kind == media::ReceiveJobKind::kUpdatePeerTracks) {
          ++updates;
          if (updates == 1) {
            // Newer state while the previous route job was in flight.
            members.members.front().camera = !camera;
            coordinator->MembersChanged(members, Clock::now());
          }
        }
        CHECK(coordinator->Reply(reply, Clock::now()));
        if (reply.kind == media::ReceiveJobKind::kUpdatePeerTracks &&
            updates == 1) {
          CHECK(coordinator->video_invalidated() &&
                !coordinator->needs_video_blank());
        }
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    CHECK(updates == 2 && !coordinator->video_invalidated());
    CHECK(state->routes.front().active == !camera &&
          state->routes.back().active == !screen);
    // Identical member notifications do not create further work.
    coordinator->MembersChanged(members, Clock::now());
    CHECK(!coordinator->video_invalidated());
    members.members.front().screen = screen;
    const auto blank_start = Clock::now();
    coordinator->MembersChanged(members, blank_start);
    CHECK(coordinator->needs_video_blank());
    coordinator->Tick(blank_start + std::chrono::seconds(2));
    CHECK(coordinator->error() == app::ErrorCode::kTimeout);
  }
  coordinator->Stop();
  CHECK(!coordinator->assigned() && !coordinator->selected());
  worker->Close();
  const auto closed_deadline = Clock::now() + std::chrono::seconds(2);
  while (!worker->closed() && Clock::now() < closed_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(worker->closed() && state->alive == 0);
}
void CheckTimeout() {
  media::ReceiverOptions options;
  options.output.identity = "explicit-output";
  auto state = std::make_shared<State>();
  auto worker = media::ReceiveWorker::Create(
      [state](const media::ReceiverOptions&, media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Backend>(state);
      });
  const auto initialize = worker->Initialize(1, options);
  CHECK(initialize && Wait(*worker, *initialize).active_path == 1);
  engine::P2pCoordinator coordinator(
      *worker, [](const std::string&, const Json&) { return true; });
  const auto now = Clock::now();
  coordinator.Arm(9, 1, "self", false, std::chrono::milliseconds(1000));
  CHECK(coordinator.Begin(
      {{"p2p",
        {{"session", "timeout"}, {"peer", "remote"}, {"role", "answerer"}}}},
      {}, now));
  coordinator.Tick(now + std::chrono::seconds(10));
  CHECK(coordinator.error() == app::ErrorCode::kTimeout);
  coordinator.Stop();
  worker->Close();
}
void CheckWireBoundaries() {
  auto state = std::make_shared<State>();
  auto worker = media::ReceiveWorker::Create(
      [state](const media::ReceiverOptions&, media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Backend>(state);
      });
  engine::P2pCoordinator coordinator(
      *worker, [](const std::string&, const Json&) { return true; });
  const auto now = Clock::now();
  coordinator.Arm(1, 1, "self", false, std::chrono::milliseconds(1000));
  CHECK(!coordinator.Begin(
      {{"p2p", {{"session", "s"}, {"peer", "self"}, {"role", "answerer"}}}}, {},
      now));
  CHECK(!coordinator.Begin(
      {{"p2p", {{"session", "s"}, {"peer", "remote"}, {"role", "glare"}}}}, {},
      now));
  CHECK(coordinator.Begin(
      {{"p2p", {{"session", "s"}, {"peer", "remote"}, {"role", "answerer"}}}},
      {}, now));
  Json candidate{{"session", "s"},
                 {"from", "remote"},
                 {"candidate", "x"},
                 {"sdp_mline_index", -1}};
  CHECK(!coordinator.Notification("p2p.candidate", candidate, now));
  candidate["sdp_mline_index"] = 18446744073709551615ULL;
  CHECK(!coordinator.Notification("p2p.candidate", candidate, now));
  candidate["sdp_mline_index"] = 0;
  candidate["candidate"] = std::string(2001, 'x');
  CHECK(!coordinator.Notification("p2p.candidate", candidate, now));
  candidate["from"] = "wrong-peer";
  CHECK(coordinator.Notification("p2p.candidate", candidate, now));
  CHECK(!coordinator.Notification(
      "p2p.offer",
      {{"session", "s"}, {"from", "remote"}, {"sdp", std::string(65537, 'x')}},
      now));
  coordinator.Stop();
  CHECK(coordinator.Notification("p2p.close", {{"session", "s"}}, now));
  CHECK(!coordinator.assigned());
}
}  // namespace
int main() {
  return TestMain([] {
    Run(true, false, false, false, false);
    Run(false, true, false, false, false);
    Run(false, false, true, false, false);
    Run(true, false, false, true, false);
    Run(true, false, false, false, true);
    // Both roles retain both receive slots for every initial source state.
    for (const bool offerer : {false, true}) {
      for (const bool camera : {false, true}) {
        for (const bool screen : {false, true}) {
          Run(offerer, false, false, false, false, camera, screen);
        }
      }
    }
    CheckTimeout();
    CheckWireBoundaries();
  });
}
