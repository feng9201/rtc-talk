// Copyright (c) 2026 rtc-rk-win contributors.
/** @file media_context_test.cpp
 *  @brief Prepared paths, fail-closed scene transfer and bounded owner jobs.
 */
#include "rtc_client/media/media_context.h"
#include <atomic>
#include <chrono>
#include <memory>
#include <string>
#include <thread>
#include <vector>
#include "rtc_client/media/receive_worker.h"
#include "test.h"
namespace media = rtc_client::media;
namespace {
struct State {
  int next = 0, owner = 0, audible = 0, fail_drain = 0, fail_activate = 0;
  std::atomic<int> live{0};
  int candidates = 0, updates = 0;
  std::vector<std::string> events;
};
class Path final : public media::MediaPath {
 public:
  explicit Path(std::shared_ptr<State> state)
      : state_(std::move(state)), id_(++state_->next) {
    ++state_->live;
  }
  ~Path() override { --state_->live; }
  media::ReceiveError Activate() override {
    state_->events.push_back("activate:" + std::to_string(id_));
    if (state_->owner != 0 && state_->owner != id_) {
      return media::ReceiveError::kInternal;
    }
    state_->owner = id_;
    if (state_->fail_activate == id_) {
      return media::ReceiveError::kDevice;
    }
    state_->audible = id_;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError Deactivate() override {
    state_->events.push_back("deactivate:" + std::to_string(id_));
    if (state_->audible == id_) {
      state_->audible = 0;
    }
    if (state_->owner == id_) {
      if (state_->fail_drain == id_) {
        return media::ReceiveError::kTimeout;
      }
      state_->owner = 0;
    }
    return media::ReceiveError::kNone;
  }
  media::ReceiveAnswer Answer(const std::string&) override {
    return {media::ReceiveError::kNone, std::to_string(id_)};
  }
  media::ReceiveAnswer CreatePeerOffer(bool video) override {
    return {media::ReceiveError::kNone, video ? "video-offer" : "audio-offer"};
  }
  media::ReceiveError ApplyPeerAnswer(
      const std::string& sdp, const std::vector<media::RemoteTrack>&) override {
    return sdp == "answer" ? media::ReceiveError::kNone
                           : media::ReceiveError::kSdp;
  }
  media::ReceiveError UpdatePeerTracks(
      const std::vector<media::RemoteTrack>&) override {
    ++state_->updates;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError AddPeerCandidate(const media::PeerCandidate&) override {
    ++state_->candidates;
    return media::ReceiveError::kNone;
  }
  media::PeerEvents TakePeerEvents() override {
    media::PeerEvent event;
    event.kind = media::PeerEventKind::kSelectedPath;
    event.path = media::PeerIcePath::kHost;
    return {{event}, false};
  }
  media::ReceiveError SetOutputGain(double) override {
    return media::ReceiveError::kNone;
  }
  media::ReceiveError SetVideoScene(const rtc_client::RenderScene&) override {
    return state_->owner == id_ ? media::ReceiveError::kNone
                                : media::ReceiveError::kInvalidArgument;
  }
  media::ReceiveSnapshot snapshot() override {
    media::ReceiveSnapshot result;
    result.audio_tracks = static_cast<std::uint32_t>(id_);
    return result;
  }

 private:
  const std::shared_ptr<State> state_;
  const int id_;
};
std::unique_ptr<media::MediaContext> Context(
    const std::shared_ptr<State>& state) {
  return std::make_unique<media::MediaContext>(
      [state](media::MediaPathKind, media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Path>(state);
      });
}
media::ReceiveReply Wait(media::ReceiveWorker& worker, std::uint64_t job) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (std::chrono::steady_clock::now() < deadline) {
    auto replies = worker.TakeReplies();
    if (!replies.empty()) {
      CHECK(replies.size() == 1 && replies.front().job == job);
      return replies.front();
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(false);
  return {};
}
void CheckContext() {
  auto state = std::make_shared<State>();
  auto context = Context(state);
  const auto first = context->PreparePath(media::MediaPathKind::kSfu);
  const auto second = context->PreparePath(media::MediaPathKind::kP2p);
  CHECK(first.id == 1 && second.id == 2 && state->live == 2);
  CHECK(context->PreparePath(media::MediaPathKind::kSfu).id == 0);
  CHECK(state->audible == 0 && state->owner == 0);
  CHECK(context->SelectPath(first.id) == media::ReceiveError::kNone);
  CHECK(context->Answer("offer").sdp == "1");
  CHECK(context->AnswerPath(second.id, "offer", {}).sdp == "2");
  CHECK(context->SetVideoScene({}) == media::ReceiveError::kNone);
  state->fail_drain = 1;
  const auto before = state->events.size();
  CHECK(context->SelectPath(second.id) == media::ReceiveError::kTimeout);
  CHECK(state->events.size() == before + 1);
  CHECK(state->audible == 0 && state->owner == 1);
  CHECK(context->active_path() == 0);
  CHECK(context->snapshot().error == media::ReceiveError::kTimeout);
  CHECK(context->SetVideoScene({}) == media::ReceiveError::kInternal);
  state->fail_drain = 0;
  CHECK(context->SelectPath(second.id) == media::ReceiveError::kNone);
  CHECK(state->owner == 2 && state->audible == 2);
  CHECK(context->RetirePath(first.id) == media::ReceiveError::kNone);
  CHECK(state->owner == 2 && state->live == 1);
  CHECK(context->SelectPath(first.id) == media::ReceiveError::kInvalidArgument);
  const auto third = context->PreparePath(media::MediaPathKind::kSfu);
  CHECK(third.id > second.id);
  state->fail_activate = 3;
  CHECK(context->SelectPath(third.id) == media::ReceiveError::kDevice);
  CHECK(state->audible == 0 && state->owner == 3);
  CHECK(context->SelectPath(second.id) == media::ReceiveError::kNone);
  CHECK(state->owner == 2 && state->audible == 2);
  state->fail_drain = 2;
  CHECK(context->RetirePath(second.id) == media::ReceiveError::kTimeout);
  CHECK(state->audible == 0 && state->owner == 2);
  CHECK(context->SelectPath(third.id) == media::ReceiveError::kTimeout);
  state->fail_drain = 0;
  CHECK(context->RetirePath(second.id) == media::ReceiveError::kNone);
  CHECK(state->owner == 0 && state->audible == 0);
  CHECK(context->RetirePath(third.id) == media::ReceiveError::kNone);
  CHECK(state->live == 0);
  CHECK(context->AnswerPath(third.id, "offer", {}).error ==
        media::ReceiveError::kInvalidArgument);
  std::weak_ptr<State> lifetime = state;
  state.reset();
  CHECK(!lifetime.expired());  // Context factory keeps its one host alive.
  context.reset();
  CHECK(lifetime.expired());
}
void CheckWorker() {
  auto state = std::make_shared<State>();
  auto worker = media::ReceiveWorker::Create(
      [state](const media::ReceiverOptions&, media::ReceiveError* error)
          -> std::unique_ptr<media::AudioReceiver> {
        auto context = Context(state);
        const auto initial = context->PreparePath(media::MediaPathKind::kSfu);
        *error = context->SelectPath(initial.id);
        return context;
      },
      2);
  CHECK(worker);
  media::ReceiverOptions options;
  options.output.identity = "explicit-output";
  const auto initialized = worker->Initialize(1, options);
  CHECK(initialized &&
        Wait(*worker, *initialized).error == media::ReceiveError::kNone);
  CHECK(state->live == 1);
  const auto prepare = worker->PreparePath(1, media::MediaPathKind::kSfu);
  CHECK(prepare);
  const auto prepared = Wait(*worker, *prepare);
  CHECK(prepared.path == 2 && prepared.error == media::ReceiveError::kNone);
  CHECK(!worker->InspectPath(1, 0));
  CHECK(!worker->InspectPath(2, prepared.path));
  const auto target_inspect = worker->InspectPath(1, prepared.path);
  CHECK(target_inspect);
  const auto target_snapshot = Wait(*worker, *target_inspect);
  CHECK(target_snapshot.kind == media::ReceiveJobKind::kPathSnapshot &&
        target_snapshot.path == prepared.path &&
        target_snapshot.active_path == 1 &&
        target_snapshot.snapshot.audio_tracks == 2);
  CHECK(state->owner == 1 && state->audible == 1);
  const auto missing_inspect = worker->InspectPath(1, 999);
  CHECK(missing_inspect && Wait(*worker, *missing_inspect).error ==
                               media::ReceiveError::kInvalidArgument);
  const auto offer_job = worker->CreatePeerOffer(1, prepared.path, true);
  CHECK(offer_job && Wait(*worker, *offer_job).sdp == "video-offer");
  const auto apply_job = worker->ApplyPeerAnswer(1, prepared.path, "answer");
  CHECK(apply_job &&
        Wait(*worker, *apply_job).error == media::ReceiveError::kNone);
  CHECK(!worker->ApplyPeerAnswer(1, prepared.path, std::string(65537, 'x')));
  const auto update = worker->UpdatePeerTracks(1, prepared.path, {});
  CHECK(update && Wait(*worker, *update).error == media::ReceiveError::kNone);
  CHECK(state->updates == 1);
  CHECK(!worker->UpdatePeerTracks(2, prepared.path, {}));
  CHECK(!worker->UpdatePeerTracks(1, 0, {}));
  // Candidate metadata is distinct from the two visible-video budget. A room
  // can offer mic/camera/screen for multiple members before selecting views.
  const auto candidate_update = worker->UpdatePeerTracks(
      1, prepared.path, std::vector<media::RemoteTrack>(64));
  CHECK(candidate_update &&
        Wait(*worker, *candidate_update).error == media::ReceiveError::kNone);
  CHECK(state->updates == 2);
  CHECK(!worker->UpdatePeerTracks(1, prepared.path,
                                  std::vector<media::RemoteTrack>(65)));
  const auto invalid_update = worker->UpdatePeerTracks(1, 999, {});
  CHECK(invalid_update && Wait(*worker, *invalid_update).error ==
                              media::ReceiveError::kInvalidArgument);
  const auto candidate_job =
      worker->AddPeerCandidate(1, prepared.path, {"candidate", "0", 0});
  CHECK(candidate_job &&
        Wait(*worker, *candidate_job).error == media::ReceiveError::kNone);
  CHECK(state->candidates == 1);
  CHECK(!worker->AddPeerCandidate(1, prepared.path,
                                  {std::string(2001, 'x'), "0", 0}));
  const auto event_job = worker->PollPeerEvents(1, prepared.path);
  CHECK(event_job);
  const auto events = Wait(*worker, *event_job);
  CHECK(events.error == media::ReceiveError::kNone &&
        events.peer_events.events.size() == 1);
  CHECK(events.peer_events.events.front().path == media::PeerIcePath::kHost);
  const auto answer = worker->AnswerPath(1, prepared.path, "offer");
  CHECK(answer && Wait(*worker, *answer).sdp == "2");
  CHECK(!worker->SelectPath(2, prepared.path));
  CHECK(!worker->SelectPath(1, 0));
  const auto select = worker->SelectPath(1, prepared.path);
  CHECK(select);
  const auto selected = Wait(*worker, *select);
  CHECK(selected.error == media::ReceiveError::kNone &&
        selected.active_path == prepared.path);
  const auto inspect = worker->Inspect(1);
  CHECK(inspect && Wait(*worker, *inspect).snapshot.audio_tracks == 2);
  const auto retire = worker->RetirePath(1, 1);
  CHECK(retire && Wait(*worker, *retire).error == media::ReceiveError::kNone);
  const auto stale = worker->AnswerPath(1, 1, "offer");
  CHECK(stale &&
        Wait(*worker, *stale).error == media::ReceiveError::kInvalidArgument);
  worker->Close();
  CHECK(!worker->PreparePath(1, media::MediaPathKind::kSfu));
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds(2);
  while (!worker->closed() && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
  }
  CHECK(worker->closed() && state->live == 0);
}
}  // namespace
int main() {
  return TestMain([] {
    CheckContext();
    CheckWorker();
  });
}
