// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receive_worker_test.cpp
 *  @brief Deterministic close barriers, capacity and generation isolation.
 */
#include "rtc_client/media/receive_worker.h"

#include <sys/wait.h>
#include <unistd.h>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include "rtc_client/client_gateway/release_guard.h"

#include "rtc_client/media/receiver.h"
#include "test.h"

namespace {
namespace media = rtc_client::media;
using Clock = std::chrono::steady_clock;
struct State {
  std::mutex mutex;
  std::condition_variable condition;
  std::thread::id owner;
  bool answer_entered = false;
  bool release_answer = false;
  bool destructor_entered = false;
  bool release_destructor = false;
  int answers = 0;
  int snapshots = 0, video_snapshots = 0;
  double gain = 0.25;
};
class Receiver final : public media::AudioReceiver {
 public:
  explicit Receiver(State* state) : state_(state) {
    state_->owner = std::this_thread::get_id();
  }
  ~Receiver() override {
    CHECK(state_->owner == std::this_thread::get_id());
    std::unique_lock<std::mutex> lock(state_->mutex);
    state_->destructor_entered = true;
    state_->condition.notify_all();
    CHECK(state_->condition.wait_for(lock, std::chrono::seconds(2), [this] {
      return state_->release_destructor;
    }));
  }
  media::ReceiveAnswer AnswerWithTracks(
      const std::string& offer,
      const std::vector<media::RemoteTrack>& tracks) override {
    CHECK(tracks.size() == 1 && tracks.front().mid == "3" &&
          tracks.front().uid == "remote-member");
    return Answer(offer);
  }
  media::ReceiveAnswer Answer(const std::string&) override {
    CHECK(state_->owner == std::this_thread::get_id());
    std::unique_lock<std::mutex> lock(state_->mutex);
    ++state_->answers;
    state_->answer_entered = true;
    state_->condition.notify_all();
    CHECK(state_->condition.wait_for(lock, std::chrono::seconds(2), [this] {
      return state_->release_answer;
    }));
    return {media::ReceiveError::kNone, "answer-must-be-cancelled"};
  }
  media::ReceiveError SetOutputGain(double gain) override {
    CHECK(state_->owner == std::this_thread::get_id());
    state_->gain = gain;
    return media::ReceiveError::kNone;
  }
  media::ReceiveSnapshot snapshot() override {
    CHECK(state_->owner == std::this_thread::get_id());
    ++state_->snapshots;
    return {};
  }
  media::VideoReceiveStatus video_status() override {
    CHECK(state_->owner == std::this_thread::get_id());
    ++state_->video_snapshots;
    media::VideoReceiveStatus status;
    status.enabled = true;
    status.route_widths[0] = 320;
    return status;
  }

 private:
  State* const state_;
};
template <typename Predicate>
void Await(Predicate predicate) {
  const auto deadline = Clock::now() + std::chrono::seconds(2);
  while (!predicate()) {
    CHECK(Clock::now() < deadline);
    std::this_thread::yield();
  }
}
media::ReceiverOptions Options() {
  media::ReceiverOptions options;
  options.output.identity = "explicit-qualified-output";
  return options;
}
void CloseBarrier() {
  State state;
  std::shared_ptr<const std::atomic<bool>> cancellation;
  auto worker = media::ReceiveWorker::Create(
      [&state, &cancellation](const media::ReceiverOptions& options,
                              media::ReceiveError* error) {
        cancellation = options.cancelled;
        CHECK(cancellation && !cancellation->load());
        *error = media::ReceiveError::kNone;
        return std::make_unique<Receiver>(&state);
      },
      2);
  CHECK(worker && worker->closed());
  CHECK(!worker->Initialize(0, Options()));
  CHECK(worker->Initialize(1, Options()));
  std::vector<media::ReceiveReply> replies;
  Await([&] {
    replies = worker->TakeReplies();
    return !replies.empty();
  });
  CHECK(replies.size() == 1 && replies[0].error == media::ReceiveError::kNone);
  CHECK(!worker->closed());
  CHECK(state.owner != std::this_thread::get_id());
  CHECK(!worker->SetOutputGain(2, 0.4));
  CHECK(!worker->SetOutputGain(1, -0.1));
  CHECK(worker->SetOutputGain(1, 0.4));
  Await([&] {
    replies = worker->TakeReplies();
    return !replies.empty();
  });
  CHECK(replies[0].kind == media::ReceiveJobKind::kSetOutputGain &&
        !replies[0].cancelled);
  CHECK(state.gain == 0.4);
  CHECK(!worker->InspectVideo(2));
  CHECK(worker->InspectVideo(1));
  Await([&] {
    replies = worker->TakeReplies();
    return !replies.empty();
  });
  CHECK(replies[0].kind == media::ReceiveJobKind::kVideoSnapshot &&
        replies[0].snapshot.video.enabled &&
        replies[0].snapshot.video.route_widths[0] == 320);
  CHECK(state.video_snapshots == 1 && state.snapshots == 0);
  CHECK(!worker->Answer(2, "old-offer"));
  CHECK(worker->Answer(
      1, "offer",
      {{"3", "consumer", "producer", "remote-member", media::RemoteKind::kVideo,
        media::RemoteSource::kScreen}}));
  {
    std::unique_lock<std::mutex> lock(state.mutex);
    CHECK(state.condition.wait_for(lock, std::chrono::seconds(2),
                                   [&] { return state.answer_entered; }));
  }
  CHECK(worker->SetOutputGain(1, 1.0));
  CHECK(!worker->Inspect(1));  // In flight + queued fill the bound.
  worker->Close();             // Must remain accepted when all slots are used.
  CHECK(!worker->closed());
  CHECK(cancellation->load());
  worker->Close();
  CHECK(!worker->Answer(1, "late-offer"));
  {
    std::unique_lock<std::mutex> lock(state.mutex);
    state.release_answer = true;
    state.condition.notify_all();
    CHECK(state.condition.wait_for(lock, std::chrono::seconds(2),
                                   [&] { return state.destructor_entered; }));
    CHECK(!worker->closed());  // A started destructor is not a close ack.
    state.release_destructor = true;
    state.condition.notify_all();
  }
  Await([&] { return worker->closed(); });
  CHECK(
      !worker->Initialize(2, Options()));  // Unconsumed results reserve slots.
  replies = worker->TakeReplies();
  CHECK(replies.size() == 2);
  for (const auto& reply : replies) {
    CHECK(reply.cancelled && reply.generation == 1 && reply.sdp.empty());
  }
  CHECK(state.answers == 1 && state.gain == 0.4);
  CHECK(!worker->Initialize(1, Options()));
  CHECK(worker->Initialize(2, Options()));
  Await([&] {
    replies = worker->TakeReplies();
    return !replies.empty();
  });
  CHECK(replies[0].generation == 2 && !replies[0].cancelled);
  worker->Close();
  Await([&] { return worker->closed(); });
}
void BlockedRelease() {
  const auto child = fork();
  CHECK(child >= 0);
  if (!child) {
    State state;
    auto worker = media::ReceiveWorker::Create(
        [&state](const auto&, media::ReceiveError* error) {
          *error = media::ReceiveError::kNone;
          return std::make_unique<Receiver>(&state);
        });
    CHECK(worker && worker->Initialize(1, Options()));
    Await([&] { return !worker->TakeReplies().empty(); });
    worker->Close();
    worker->Close();
    {
      std::unique_lock<std::mutex> lock(state.mutex);
      CHECK(state.condition.wait_for(lock, std::chrono::seconds(1),
                                     [&] { return state.destructor_entered; }));
    }
    CHECK(!worker->closed());
    rtc_client::client_gateway::ReleaseGuard guard(
        std::chrono::milliseconds(100));
    worker.reset();
    std::_Exit(1);
  }
  int status = 0;
  CHECK(waitpid(child, &status, 0) == child);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 74);
}
void FailedInitialization() {
  auto worker = media::ReceiveWorker::Create(
      [](const media::ReceiverOptions&,
         media::ReceiveError* error) -> std::unique_ptr<media::AudioReceiver> {
        *error = media::ReceiveError::kDevice;
        return nullptr;
      },
      1);
  CHECK(worker->Initialize(1, Options()));
  std::vector<media::ReceiveReply> replies;
  Await([&] {
    replies = worker->TakeReplies();
    return !replies.empty();
  });
  CHECK(replies[0].error == media::ReceiveError::kDevice);
  CHECK(!worker->Answer(1, "offer"));
  worker->Close();
  Await([&] { return worker->closed(); });
  CHECK(!media::ReceiveWorker::Create({}, 1));
  CHECK(!media::ReceiveWorker::Create(
      [](const media::ReceiverOptions&, media::ReceiveError*) {
        return std::unique_ptr<media::AudioReceiver>{};
      },
      65));
}
}  // namespace
int main() {
  return TestMain([] {
    BlockedRelease();
    CloseBarrier();
    FailedInitialization();
  });
}
