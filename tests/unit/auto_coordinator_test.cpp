// Copyright (c) 2026 rtc-rk-win contributors.
/** @file auto_coordinator_test.cpp
 *  @brief Real owner queue, guarded handover, delayed ACK and repeat cycles.
 */
#include "auto_coordinator.h"
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "auto_backend_fixture.h"
#include "rtc_client/media/media_context.h"
#include "rtc_client/media/video_decode_gate.h"
#include "test.h"
namespace eng = rtc_client::engine;
namespace media = rtc_client::media;
namespace app = rtc_client::application;
using Json = rtc_client::protocol::Json;
using Clock = std::chrono::steady_clock;
namespace {
using State = auto_fixture::State;
using Path = auto_fixture::Path;
media::ReceiveReply Wait(media::ReceiveWorker& worker, std::uint64_t id = 0) {
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (Clock::now() < deadline) {
    auto replies = worker.TakeReplies();
    if (!replies.empty()) {
      CHECK(replies.size() == 1 && (id == 0 || replies[0].job == id));
      return replies[0];
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(false);
  return {};
}
std::unique_ptr<media::ReceiveWorker> CreateWorker(
    const std::shared_ptr<State>& state) {
  return media::ReceiveWorker::Create(
      [state](const auto&, media::ReceiveError* error) {
        auto context = std::make_unique<media::MediaContext>(
            [state](auto kind, auto* result) {
              *result = media::ReceiveError::kNone;
              return std::make_unique<Path>(state, kind);
            });
        const auto path = context->PreparePath(media::MediaPathKind::kSfu);
        *error = context->SelectPath(path.id);
        return context;
      },
      2);
}
void Run(bool offerer, bool fail_sfu, bool late_offer = false,
         bool capacity_timeout = false, bool sfu_only = false,
         bool fail_rollback = false) {
  auto state = std::make_shared<State>();
  auto worker = CreateWorker(state);
  media::ReceiverOptions options;
  options.output.identity = "qualified";
  const auto init = worker->Initialize(1, options);
  CHECK(init);
  const auto initial = Wait(*worker, *init);
  CHECK(initial.active_path == 1);
  std::unique_ptr<eng::AutoCoordinator> coordinator;
  std::map<std::string, rtc_client::RpcResult> acks;
  coordinator = std::make_unique<eng::AutoCoordinator>(
      *worker,
      [&](const std::string& method, const Json& data) {
        if (method == "p2p.offer") {
          CHECK(coordinator->Notification("p2p.answer",
                                          {{"session", data.at("session")},
                                           {"from", "peer"},
                                           {"sdp", "p2p-answer"}},
                                          Clock::now()));
        }
        return true;
      },
      [&](const rtc_client::ServerRequest& request,
          const rtc_client::RpcResult& result) {
        CHECK(acks.count(request.id) == 0);
        acks[request.id] = result;
        return true;
      });
  coordinator->Arm(
      7, 1, "self", true, std::chrono::milliseconds(1000),
      sfu_only ? app::MediaPreference::kSfu : app::MediaPreference::kAuto);
  coordinator->InitialPath(1);
  app::MembersSnapshot members;
  members.members = {{"peer", "Peer"}};
  members.members[0].camera = true;
  members.members[0].screen = false;
  CHECK(coordinator->Joined({{"media_mode", "sfu"}}, members, Clock::now()));
  CHECK(coordinator->actual() == app::MediaMode::kSfu);
  int late_count = 0;
  Json consumers = Json::array();
  if (late_offer) {
    for (const auto* source : {"camera", "screen"}) {
      consumers.push_back({{"mid", source},
                           {"consumer_id", source},
                           {"producer_id", source},
                           {"uid", "peer"},
                           {"kind", "video"},
                           {"source", source}});
    }
    for (int i = 0; i < 4; ++i) {
      const auto identity = "audio-" + std::to_string(i);
      consumers.push_back({{"mid", identity},
                           {"consumer_id", identity},
                           {"producer_id", identity},
                           {"uid", "peer"},
                           {"kind", "audio"},
                           {"source", "mic"}});
    }
  }

  int source_replies = 0;
  auto pump = [&] {
    if (coordinator->needs_blank() && late_offer && late_count > 0) {
      coordinator->Blanked();
    }
    coordinator->Tick(Clock::now());
    for (auto reply : worker->TakeReplies()) {
      if (fail_rollback && state->fail_answer &&
          reply.kind == media::ReceiveJobKind::kPathSnapshot) {
        reply.error = media::ReceiveError::kNetwork;
        CHECK(coordinator->Reply(reply, Clock::now()));
        CHECK(coordinator->error() == app::ErrorCode::kNetwork);
        return;
      }
      auto wrong = reply;
      wrong.generation = 77;
      CHECK(!coordinator->Reply(wrong, Clock::now()));
      if (coordinator->phase() == 0 &&
          coordinator->actual() == app::MediaMode::kSfu) {
        wrong = reply;
        wrong.kind = media::ReceiveJobKind::kSetOutputGain;
        CHECK(!coordinator->Reply(wrong, Clock::now()));
        wrong = reply;
        wrong.path = 999;
        CHECK(!coordinator->Reply(wrong, Clock::now()));
      }
      CHECK(coordinator->Reply(reply, Clock::now()));
      CHECK(!coordinator->Reply(reply, Clock::now()));
      if (reply.kind == media::ReceiveJobKind::kUpdatePeerTracks &&
          coordinator->actual() == app::MediaMode::kSfu &&
          coordinator->phase() == 0) {
        ++source_replies;
      }
      if (late_offer && reply.kind == media::ReceiveJobKind::kAnswerPath &&
          late_count == 0) {
        CHECK(!acks.count("sfu-0"));
        coordinator->Request({1,
                              4,
                              "late-offer",
                              "sfu.offer",
                              {{"sdp", "sfu-offer"}, {"consumers", consumers}}},
                             members, Clock::now());
        ++late_count;
      }
    }
    CHECK(coordinator->error() == app::ErrorCode::kNone);
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  };
  auto until = [&](auto predicate) {
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (!predicate() && Clock::now() < deadline) {
      pump();
    }
    CHECK(predicate());
  };
  if (sfu_only) {
    coordinator->Request(
        {1, 1, "forbidden-p2p", "room.mediaMode", {{"mode", "p2p"}}}, members,
        Clock::now());
    CHECK(!acks.at("forbidden-p2p").ok && acks.at("forbidden-p2p").code == 488);
    CHECK(!coordinator->Joined({{"media_mode", "p2p"}}, members, Clock::now()));
    CHECK(coordinator->Notification("p2p.close", Json::object(), Clock::now()));
    for (int i = 0; i < 2; ++i) {
      const auto id = "sfu-only-" + std::to_string(i);
      coordinator->Request({1, 2, id, "sfu.offer", {{"sdp", "sfu-offer"}}},
                           members, Clock::now());
      CHECK(!coordinator->invalidated() && !coordinator->needs_blank());
      until([&] { return acks.count(id) != 0; });
      CHECK(acks.at(id).ok && state->pauses == 0 && state->live == 1);
      CHECK(coordinator->actual() == app::MediaMode::kSfu);
    }
  }
  for (int cycle = 0; !sfu_only && cycle < 2; ++cycle) {
    const std::string session = "session-" + std::to_string(cycle);
    rtc_client::ServerRequest mode{
        1,
        1,
        "p2p-" + std::to_string(cycle),
        "room.mediaMode",
        {{"mode", "p2p"},
         {"p2p_video", true},
         {"p2p",
          {{"session", session},
           {"peer", "peer"},
           {"role", offerer ? "offerer" : "answerer"}}}}};
    coordinator->Request(mode, members, Clock::now());
    CHECK(acks.at(mode.id).ok && coordinator->needs_blank());
    for (int i = 0; i < 3; ++i) {
      pump();
    }
    CHECK(state->pauses ==
          cycle * 4);  // Never alter decoder ownership before GUI ACK.
    coordinator->Blanked();
    if (!offerer) {
      CHECK(coordinator->Notification(
          "p2p.offer",
          {{"session", session}, {"from", "peer"}, {"sdp", "p2p-offer"}},
          Clock::now()));
    }
    until([&] {
      return coordinator->phase() == 0 &&
             coordinator->actual() == app::MediaMode::kP2p;
    });
    CHECK(state->live == 2 && state->pools == 2);
    rtc_client::ServerRequest fallback{1,
                                       2,
                                       "sfu-" + std::to_string(cycle),
                                       "room.mediaMode",
                                       {{"mode", "sfu"}}};
    coordinator->Request(fallback, members, Clock::now());
    CHECK(!acks.count(fallback.id) && coordinator->needs_blank());
    coordinator->Blanked();
    until([&] { return coordinator->refresh_requested(); });
    const auto reset = coordinator->RefreshStarted();
    coordinator->RefreshResult(reset - 1, true,
                               true);  // Stale reset completion is ignored.
    coordinator->RefreshResult(reset, true, false);
    if (fail_sfu) {
      state->fail_answer = true;
    }
    rtc_client::ServerRequest offer{
        1,
        3,
        "offer-" + std::to_string(cycle),
        "sfu.offer",
        {{"sdp", "sfu-offer"}, {"consumers", consumers}}};
    coordinator->Request(offer, members, Clock::now());
    if (fail_rollback) {
      until([&] { return coordinator->error() == app::ErrorCode::kNetwork; });
      CHECK(!acks.at(fallback.id).ok && !acks.at(offer.id).ok);
      return;
    }
    until([&] { return coordinator->phase() == 0; });
    if (fail_sfu) {
      CHECK(!acks.at(fallback.id).ok && !acks.at(offer.id).ok);
      CHECK(coordinator->actual() == app::MediaMode::kP2p && state->live == 2);
      break;
    }
    CHECK(acks.at(offer.id).ok &&
          acks.at(offer.id).data.at("sdp") == "sfu-answer");
    CHECK(acks.at(fallback.id).ok &&
          coordinator->actual() == app::MediaMode::kSfu);
    CHECK(state->live == 1 && state->pools == 2);
    if (late_offer) {
      CHECK(acks.at("late-offer").ok);
      CHECK(state->cameras == 1 && state->screens == 0);
      members.members[0].camera = false;
      members.members[0].screen = true;
      const auto pauses = state->pauses.load();
      const auto probe1 = worker->InspectPath(1, 1);
      const auto probe2 = worker->InspectPath(1, 1);
      CHECK(probe1 && probe2);
      coordinator->MembersChanged(members, Clock::now());
      coordinator->Tick(Clock::now());
      CHECK(coordinator->error() == app::ErrorCode::kNone);
      CHECK(!coordinator->invalidated() && !coordinator->needs_blank());
      if (capacity_timeout) {
        const auto blocked = Clock::now();
        coordinator->MembersChanged(members,
                                    blocked + std::chrono::milliseconds(900));
        coordinator->Tick(blocked + std::chrono::milliseconds(900));
        CHECK(coordinator->error() == app::ErrorCode::kNone);
        coordinator->Tick(blocked + std::chrono::milliseconds(1100));
        CHECK(coordinator->error() == app::ErrorCode::kCapacity);
        CHECK(state->pauses == pauses && state->owner == 1);
        break;
      }
      std::size_t probes = 0;
      const auto probe_deadline = Clock::now() + std::chrono::seconds(2);
      while (probes != 2 && Clock::now() < probe_deadline) {
        for (const auto& reply : worker->TakeReplies()) {
          CHECK(reply.job == *probe1 || reply.job == *probe2);
          ++probes;
        }
        std::this_thread::yield();
      }
      CHECK(probes == 2);
      pump();
      CHECK(!coordinator->needs_blank() && !coordinator->invalidated());
      until([&] { return state->updates == 1; });
      CHECK(state->updates == 1 && state->cameras == 0 && state->screens == 1);
      CHECK(state->pauses == pauses && coordinator->phase() == 0);
      for (int update = 0; update < 2; ++update) {
        auto replacement = consumers;
        if (update == 0) {
          replacement.erase(replacement.begin());
        }
        const auto id = "subscription-" + std::to_string(update);
        coordinator->Request(
            {1,
             5,
             id,
             "sfu.offer",
             {{"sdp", "sfu-offer"}, {"consumers", replacement}}},
            members, Clock::now());
        CHECK(!coordinator->invalidated() && !coordinator->needs_blank());
        until([&] { return acks.count(id) != 0; });
        CHECK(acks.at(id).ok && state->pauses == pauses);
        CHECK(coordinator->actual() == app::MediaMode::kSfu &&
              state->live == 1);
      }
      // A pending update must not overwrite newer rapid toggles when it
      // completes.
      const auto before_replies = source_replies;
      const auto before_updates = state->updates.load();
      members.members[0].camera = true;
      members.members[0].screen = false;
      coordinator->MembersChanged(members, Clock::now());
      coordinator->Tick(Clock::now());
      for (bool camera : {false, true, false}) {
        members.members[0].camera = camera;
        members.members[0].screen = !camera;
        coordinator->MembersChanged(members, Clock::now());
        coordinator->Tick(Clock::now());
        CHECK(!coordinator->invalidated() && !coordinator->needs_blank());
      }
      until([&] { return source_replies == before_replies + 2; });
      CHECK(state->updates == before_updates + 2 && state->cameras == 0 &&
            state->screens == 1);
      CHECK(state->pauses == pauses && state->owner == 1);
      break;
    }
    CHECK(coordinator->Notification("p2p.close", {{"session", session}},
                                    Clock::now()));
    CHECK(coordinator->actual() == app::MediaMode::kSfu);
  }
  coordinator->Stop();
  worker->Close();
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (!worker->closed() && Clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(worker->closed() && state->live == 0);
}
enum class PendingAction {
  kSfu,
  kPeerClosed,
  kStop,
  kPreparingSfu,
  kPreparingPeerClosed,
  kPreparingLateSfu
};
void CheckPendingPeerCancellation(PendingAction action) {
  auto state = std::make_shared<State>();
  auto worker = CreateWorker(state);
  media::ReceiverOptions options;
  options.output.identity = "qualified";
  const auto init = worker->Initialize(1, options);
  CHECK(init && Wait(*worker, *init).active_path == 1);
  std::map<std::string, rtc_client::RpcResult> acks;
  eng::AutoCoordinator coordinator(
      *worker,
      [](const std::string& method, const Json&) {
        CHECK(method != "p2p.offer");
        return true;
      },
      [&](const rtc_client::ServerRequest& request,
          const rtc_client::RpcResult& result) {
        CHECK(acks.count(request.id) == 0);
        acks.emplace(request.id, result);
        return true;
      });
  coordinator.Arm(7, 1, "self", true, std::chrono::milliseconds(1000));
  coordinator.InitialPath(1);
  app::MembersSnapshot members;
  members.ready = true;
  members.members = {{"peer", "Peer"}};
  CHECK(coordinator.Joined({{"media_mode", "sfu"}}, members, Clock::now()));
  coordinator.Request({1, 1, "offer", "sfu.offer", {{"sdp", "sfu-offer"}}},
                      members, Clock::now());
  coordinator.Tick(Clock::now());  // Keep the answer reply unconsumed.
  coordinator.Request(
      {1,
       2,
       "peer-start",
       "room.mediaMode",
       {{"mode", "p2p"},
        {"p2p_video", true},
        {"p2p",
         {{"session", "pending"}, {"peer", "peer"}, {"role", "offerer"}}}}},
      members, Clock::now());
  CHECK(acks.at("peer-start").ok && !coordinator.invalidated());
  if (action == PendingAction::kPreparingSfu ||
      action == PendingAction::kPreparingPeerClosed ||
      action == PendingAction::kPreparingLateSfu) {
    CHECK(coordinator.Reply(Wait(*worker), Clock::now()));
    CHECK(coordinator.needs_blank());
    coordinator.Blanked();
    coordinator.Tick(Clock::now());
    auto paused = Wait(*worker);
    CHECK(paused.kind == media::ReceiveJobKind::kSuspendVideo);
    CHECK(coordinator.Reply(paused, Clock::now()));
    coordinator.Tick(Clock::now());
    auto prepared = Wait(*worker);
    CHECK(prepared.kind == media::ReceiveJobKind::kPreparePath &&
          prepared.path == 2);
    if (action != PendingAction::kPreparingPeerClosed) {
      coordinator.Request(
          {1, 3, "keep-sfu", "room.mediaMode", {{"mode", "sfu"}}}, members,
          Clock::now());
    } else {
      CHECK(coordinator.Notification("p2p.close", {{"session", "pending"}},
                                     Clock::now()));
    }
    coordinator.Tick(Clock::now());
    const auto completed =
        Clock::now() + (action == PendingAction::kPreparingLateSfu
                            ? std::chrono::milliseconds(1100)
                            : std::chrono::milliseconds(0));
    if (action == PendingAction::kPreparingLateSfu) {
      std::this_thread::sleep_until(completed);
    }
    CHECK(coordinator.Reply(prepared, Clock::now()));
    const auto deadline = Clock::now() + std::chrono::seconds(2);
    while (coordinator.phase() != 0 && Clock::now() < deadline) {
      coordinator.Tick(Clock::now());
      for (const auto& result : worker->TakeReplies()) {
        CHECK(coordinator.Reply(result, Clock::now()));
      }
      CHECK(coordinator.error() == app::ErrorCode::kNone);
      std::this_thread::yield();
    }
    CHECK(coordinator.phase() == 0 &&
          coordinator.actual() == app::MediaMode::kSfu);
    CHECK(state->live == 1 && state->owner == 1);
    if (action != PendingAction::kPreparingPeerClosed) {
      CHECK(acks.at("keep-sfu").ok);
    }
    coordinator.Stop();
    worker->Close();
    while (!worker->closed() && Clock::now() < deadline) {
      std::this_thread::yield();
    }
    CHECK(worker->closed() && state->live == 0);
    return;
  }
  if (action == PendingAction::kSfu) {
    coordinator.Request({1, 3, "keep-sfu", "room.mediaMode", {{"mode", "sfu"}}},
                        members, Clock::now());
    CHECK(acks.at("keep-sfu").ok);
  } else if (action == PendingAction::kPeerClosed) {
    CHECK(coordinator.Notification("p2p.close", {{"session", "obsolete"}},
                                   Clock::now()));
    CHECK(coordinator.Notification("p2p.close", {{"session", "pending"}},
                                   Clock::now()));
  } else {
    coordinator.Stop();
    CHECK(!acks.at("offer").ok && acks.at("offer").code == 487);
  }
  const auto reply = Wait(*worker);
  CHECK(reply.kind == media::ReceiveJobKind::kAnswerPath && reply.path == 1);
  CHECK(coordinator.Reply(reply, Clock::now()) ==
        (action != PendingAction::kStop));
  coordinator.Tick(Clock::now());
  if (action != PendingAction::kStop) {
    CHECK(acks.at("offer").ok);
    CHECK(coordinator.actual() == app::MediaMode::kSfu &&
          coordinator.phase() == 0);
    CHECK(!coordinator.invalidated() && state->pauses == 0 && state->live == 1);
  } else {
    CHECK(acks.size() == 2 && coordinator.actual() == app::MediaMode::kUnknown);
  }
  coordinator.Stop();
  worker->Close();
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (!worker->closed() && Clock::now() < deadline) {
    std::this_thread::yield();
  }
  CHECK(worker->closed() && state->live == 0);
}
void CheckSelectedPeerClose(bool resume_inflight) {
  auto state = std::make_shared<State>();
  auto worker = CreateWorker(state);
  media::ReceiverOptions options;
  options.output.identity = "qualified";
  const auto initialized = worker->Initialize(1, options);
  CHECK(initialized && Wait(*worker, *initialized).active_path == 1);
  std::unique_ptr<eng::AutoCoordinator> coordinator;
  std::map<std::string, rtc_client::RpcResult> acks;
  coordinator = std::make_unique<eng::AutoCoordinator>(
      *worker,
      [&](const std::string& method, const Json& data) {
        if (method == "p2p.offer") {
          CHECK(coordinator->Notification("p2p.answer",
                                          {{"session", data.at("session")},
                                           {"from", "peer"},
                                           {"sdp", "p2p-answer"}},
                                          Clock::now()));
        }
        return true;
      },
      [&](const rtc_client::ServerRequest& request,
          const rtc_client::RpcResult& result) {
        CHECK(acks.count(request.id) == 0);
        acks.emplace(request.id, result);
        return true;
      });
  coordinator->Arm(7, 1, "self", true, std::chrono::milliseconds(1000));
  coordinator->InitialPath(1);
  app::MembersSnapshot members;
  members.members = {{"peer", "Peer"}};
  CHECK(coordinator->Joined({{"media_mode", "sfu"}}, members, Clock::now()));
  coordinator->Request({1, 1, "initial", "sfu.offer", {{"sdp", "sfu-offer"}}},
                       members, Clock::now());
  coordinator->Tick(Clock::now());
  CHECK(coordinator->Reply(Wait(*worker), Clock::now()));
  coordinator->Request(
      {1,
       2,
       "p2p",
       "room.mediaMode",
       {{"mode", "p2p"},
        {"p2p_video", true},
        {"p2p",
         {{"session", "selected"}, {"peer", "peer"}, {"role", "offerer"}}}}},
      members, Clock::now());
  coordinator->Blanked();
  const auto deadline = Clock::now() + std::chrono::seconds(3);
  while (coordinator->actual() != app::MediaMode::kP2p &&
         Clock::now() < deadline) {
    coordinator->Tick(Clock::now());
    for (const auto& reply : worker->TakeReplies()) {
      CHECK(coordinator->Reply(reply, Clock::now()));
    }
    CHECK(coordinator->error() == app::ErrorCode::kNone);
    std::this_thread::yield();
  }
  CHECK(coordinator->actual() == app::MediaMode::kP2p && state->owner == 2);
  CHECK(coordinator->phase() != 0);
  std::optional<media::ReceiveReply> resume;
  if (resume_inflight) {
    coordinator->Tick(Clock::now());  // Retire old display ownership.
    coordinator->Tick(Clock::now());  // Resume job is accepted but unconsumed.
    resume = Wait(*worker);
    CHECK(resume->kind == media::ReceiveJobKind::kSuspendVideo);
  }
  CHECK(coordinator->Notification("p2p.close", {{"session", "selected"}},
                                  Clock::now()));
  if (resume) {
    CHECK(coordinator->Reply(*resume, Clock::now()));
  }
  while (!(coordinator->phase() == 0 &&
           coordinator->actual() == app::MediaMode::kSfu) &&
         Clock::now() < deadline) {
    if (coordinator->needs_blank()) {
      coordinator->Blanked();
    }
    coordinator->Tick(Clock::now());
    if (coordinator->refresh_requested()) {
      const auto revision = coordinator->RefreshStarted();
      coordinator->RefreshResult(revision, true, false);
      coordinator->Request(
          {1, 3, "fallback", "sfu.offer", {{"sdp", "sfu-offer"}}}, members,
          Clock::now());
    }
    for (const auto& reply : worker->TakeReplies()) {
      CHECK(coordinator->Reply(reply, Clock::now()));
    }
    CHECK(coordinator->error() == app::ErrorCode::kNone);
    std::this_thread::yield();
  }
  CHECK(coordinator->phase() == 0 &&
        coordinator->actual() == app::MediaMode::kSfu);
  CHECK(state->live == 1 && state->owner == 1 && acks.at("fallback").ok);
  coordinator->Stop();
  worker->Close();
  while (!worker->closed() && Clock::now() < deadline) {
    std::this_thread::yield();
  }
  CHECK(worker->closed() && state->live == 0);
}
void Gate() {
  media::VideoDecodeGate gate;
  auto lease = gate.Register();
  CHECK(lease && gate.Enter(lease));
  gate.Pause();
  CHECK(!gate.Enter(lease) && !gate.drained());
  auto next = gate.Register();
  CHECK(next && !gate.Enter(next));
  lease->drained.store(true);
  CHECK(gate.drained());
  gate.Resume();
  CHECK(gate.Enter(next));
  next->drained.store(true);
  CHECK(gate.Bind(1, {101, 102}));
  CHECK(gate.Bind(2, {201, 202}));
  CHECK(!gate.Bind(2, {101}));
  CHECK(gate.Select(1));
  CHECK(gate.Route(lease, 101) && !gate.Route(next, 201));
  CHECK(gate.Enter(lease));
  CHECK(!gate.Select(2));  // An undisposed pool cannot change owners.
  gate.Pause();
  lease->drained.store(true);
  CHECK(gate.Select(2));
  gate.Resume();
  CHECK(!gate.Route(lease, 101) && gate.Route(next, 201));
  CHECK(!gate.Allowed(lease) && gate.Allowed(next));
  CHECK(gate.Enter(next));
  next->drained.store(true);
  gate.Unbind(2);
  CHECK(!gate.Route(next, 201));
}
}  // namespace
int main() {
  return TestMain([] {
    Gate();
    CheckSelectedPeerClose(false);
    CheckSelectedPeerClose(true);
    CheckPendingPeerCancellation(PendingAction::kSfu);
    CheckPendingPeerCancellation(PendingAction::kPeerClosed);
    CheckPendingPeerCancellation(PendingAction::kStop);
    CheckPendingPeerCancellation(PendingAction::kPreparingSfu);
    CheckPendingPeerCancellation(PendingAction::kPreparingPeerClosed);
    CheckPendingPeerCancellation(PendingAction::kPreparingLateSfu);
    Run(true, false);
    Run(false, false);
    Run(true, true);
    Run(true, true, false, false, false, true);
    Run(true, false, true);
    Run(true, false, true, true);
    Run(true, false, false, false, true);
  });
}
