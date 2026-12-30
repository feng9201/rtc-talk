// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receive_worker.cpp
 *  @brief Poll-based media completion keeps SDK callbacks off the control loop.
 */
#include "rtc_client/media/receive_worker.h"
#include <cmath>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "rtc_client/media/receiver.h"

namespace rtc_client::media {
namespace {
struct PathInput {
  MediaPathKind kind = MediaPathKind::kSfu;
  std::uint64_t id = 0;
  bool video = false;
  PeerCandidate candidate{};
};
}  // namespace
class ReceiveWorker::Impl final {
 public:
  Impl(ReceiverFactory factory, std::size_t capacity)
      : factory_(std::move(factory)), capacity_(capacity) {
    replies_.reserve(capacity_);
  }
  void Start() {
    thread_ = std::thread([this] { Run(); });
  }
  ~Impl() {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (cancelled_)
        cancelled_->store(true);
      exiting_ = closing_ = true;
      accepting_ = false;
    }
    condition_.notify_one();
    if (thread_.joinable()) {
      thread_.join();
    }
  }
  std::optional<std::uint64_t> Submit(ReceiveJobKind kind,
                                      std::uint64_t generation,
                                      ReceiverOptions options, std::string sdp,
                                      std::vector<RemoteTrack> tracks = {},
                                      RenderScene scene = {},
                                      PathInput path = {}) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (exiting_ || closing_ || generation == 0 || outstanding_ >= capacity_ ||
        next_job_ == std::numeric_limits<std::uint64_t>::max()) {
      return std::nullopt;
    }
    const bool initialize = kind == ReceiveJobKind::kInitialize;
    if (initialize
            ? (!closed_ || outstanding_ != 0 || generation <= generation_)
            : (!accepting_ || !initialized_ || generation != generation_)) {
      return std::nullopt;
    }
    Job job{next_job_,          generation,     kind,
            std::move(options), std::move(sdp), std::move(tracks),
            std::move(scene),   std::move(path)};
    try {
      if (initialize) {
        cancelled_ = std::make_shared<std::atomic<bool>>(false);
        job.options.cancelled = cancelled_;
      }
      queue_.push_back(std::move(job));
    } catch (...) {
      return std::nullopt;
    }
    if (initialize) {
      generation_ = generation;
      closed_ = false;
      accepting_ = true;
    }
    ++outstanding_;
    const auto id = next_job_++;
    condition_.notify_one();
    return id;
  }
  void Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    accepting_ = false;
    if (!closed_) {
      if (cancelled_)
        cancelled_->store(true);
      closing_ = true;
    }
    condition_.notify_one();
  }
  bool closed() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return closed_;
  }
  std::vector<ReceiveReply> TakeReplies() {
    std::vector<ReceiveReply> result;
    result.reserve(capacity_);  // Allocate before releasing reserved slots.
    std::lock_guard<std::mutex> lock(mutex_);
    result.swap(replies_);
    outstanding_ -= result.size();
    return result;
  }

 private:
  struct Job {
    std::uint64_t id;
    std::uint64_t generation;
    ReceiveJobKind kind;
    ReceiverOptions options;
    std::string sdp;
    std::vector<RemoteTrack> tracks;
    RenderScene scene;
    PathInput path;
  };
  static ReceiveReply Cancelled(const Job& job) {
    ReceiveReply reply;
    reply.job = job.id;
    reply.generation = job.generation;
    reply.kind = job.kind;
    reply.path = job.path.id;
    reply.cancelled = true;
    return reply;
  }
  void Run() {
    std::unique_ptr<AudioReceiver>
        receiver;  // Created/destroyed on this thread.
    for (;;) {
      std::unique_lock<std::mutex> lock(mutex_);
      condition_.wait(
          lock, [this] { return exiting_ || closing_ || !queue_.empty(); });
      if (exiting_ || closing_) {
        while (!queue_.empty()) {
          replies_.push_back(Cancelled(queue_.front()));
          queue_.pop_front();
        }
        lock.unlock();
        receiver.reset();
        lock.lock();
        initialized_ = accepting_ = closing_ = false;
        closed_ = true;  // Only after SDK threads/resources have been released.
        if (exiting_) {
          return;
        }
        continue;
      }
      Job job = std::move(queue_.front());
      queue_.pop_front();
      lock.unlock();
      ReceiveReply reply;
      reply.job = job.id;
      reply.generation = job.generation;
      reply.kind = job.kind;
      reply.scene_revision = job.scene.revision;
      reply.path = job.path.id;
      try {
        if (job.kind == ReceiveJobKind::kInitialize) {
          job.options.generation = job.generation;
          receiver = factory_(job.options, &reply.error);
          if (!receiver && reply.error == ReceiveError::kNone) {
            reply.error = ReceiveError::kInternal;
          }
        } else if (!receiver) {
          reply.error = ReceiveError::kInternal;
        } else if (job.kind == ReceiveJobKind::kVideoSnapshot) {
          reply.snapshot.video = receiver->video_status();
        } else if (job.kind == ReceiveJobKind::kSuspendVideo) {
          reply.error = receiver->SuspendVideo(job.path.video);
        } else if (job.kind == ReceiveJobKind::kPathSnapshot) {
          reply.snapshot = receiver->SnapshotPath(job.path.id);
          reply.error = reply.snapshot.error;
        } else if (job.kind == ReceiveJobKind::kCreatePeerOffer) {
          auto offer = receiver->CreateOfferPath(job.path.id, job.path.video);
          reply.error = offer.error;
          reply.sdp = std::move(offer.sdp);
        } else if (job.kind == ReceiveJobKind::kApplyPeerAnswer) {
          reply.error =
              receiver->ApplyAnswerPath(job.path.id, job.sdp, job.tracks);
        } else if (job.kind == ReceiveJobKind::kUpdatePeerTracks) {
          reply.error = receiver->UpdateTracksPath(job.path.id, job.tracks);
          reply.snapshot = receiver->SnapshotPath(job.path.id);
        } else if (job.kind == ReceiveJobKind::kAddPeerCandidate) {
          reply.error =
              receiver->AddCandidatePath(job.path.id, job.path.candidate);
        } else if (job.kind == ReceiveJobKind::kPollPeerEvents) {
          reply.peer_events = receiver->TakePathEvents(job.path.id);
          reply.error = reply.peer_events.overflow ? ReceiveError::kInternal
                                                   : ReceiveError::kNone;
        } else if (job.kind == ReceiveJobKind::kPreparePath) {
          const auto prepared = receiver->PreparePath(job.path.kind);
          reply.error = prepared.error;
          reply.path = prepared.id;
        } else if (job.kind == ReceiveJobKind::kSelectPath) {
          reply.error = receiver->SelectPath(job.path.id);
        } else if (job.kind == ReceiveJobKind::kRetirePath) {
          reply.error = receiver->RetirePath(job.path.id);
        } else if (job.kind == ReceiveJobKind::kAnswerPath) {
          auto answer = receiver->AnswerPath(job.path.id, job.sdp, job.tracks);
          reply.error = answer.error;
          reply.sdp = std::move(answer.sdp);
          if (reply.error == ReceiveError::kNone) {
            reply.snapshot = receiver->SnapshotPath(job.path.id);
          }
        } else if (job.kind == ReceiveJobKind::kAnswer) {
          auto answer = receiver->AnswerWithTracks(job.sdp, job.tracks);
          reply.error = answer.error;
          reply.sdp = std::move(answer.sdp);
          reply.snapshot.video = receiver->video_status();
        } else if (job.kind == ReceiveJobKind::kSetVideoScene) {
          reply.error = receiver->SetVideoScene(job.scene);
          reply.snapshot.video = receiver->video_status();
        } else if (job.kind == ReceiveJobKind::kSetOutputGain) {
          reply.error = receiver->SetOutputGain(job.options.output.gain);
        } else {
          reply.snapshot = receiver->snapshot();
          reply.error = reply.snapshot.error;
        }
      } catch (...) {
        reply.error = ReceiveError::kInternal;
      }
      if (receiver) {
        reply.active_path = receiver->active_path();
      }
      lock.lock();
      if (closing_ || exiting_ || job.generation != generation_) {
        reply = Cancelled(job);
      } else if (job.kind == ReceiveJobKind::kInitialize) {
        initialized_ = receiver && reply.error == ReceiveError::kNone;
      }
      replies_.push_back(std::move(reply));
    }
  }

  const ReceiverFactory factory_;
  const std::size_t capacity_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::deque<Job> queue_;
  std::vector<ReceiveReply> replies_;
  std::shared_ptr<std::atomic<bool>> cancelled_;
  std::thread thread_;
  std::uint64_t generation_ = 0;
  std::uint64_t next_job_ = 1;
  std::size_t outstanding_ = 0;
  bool closed_ = true;
  bool closing_ = false;
  bool accepting_ = false;
  bool initialized_ = false;
  bool exiting_ = false;
};

std::unique_ptr<ReceiveWorker> ReceiveWorker::Create(ReceiverFactory factory,
                                                     std::size_t capacity) {
  if (!factory || capacity == 0 || capacity > 64) {
    return nullptr;
  }
  try {
    auto impl = std::make_unique<Impl>(std::move(factory), capacity);
    impl->Start();
    return std::unique_ptr<ReceiveWorker>(new ReceiveWorker(std::move(impl)));
  } catch (...) {
    return nullptr;
  }
}
ReceiveWorker::ReceiveWorker(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
ReceiveWorker::~ReceiveWorker() = default;
std::optional<std::uint64_t> ReceiveWorker::Initialize(
    std::uint64_t generation, ReceiverOptions options) {
  if (!ValidReceiverOptions(options)) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kInitialize, generation,
                       std::move(options), {});
}
std::optional<std::uint64_t> ReceiveWorker::Answer(
    std::uint64_t generation, std::string sdp,
    std::vector<RemoteTrack> tracks) {
  if (tracks.size() > 64 || sdp.empty() || sdp.size() > 128 * 1024 ||
      sdp.find('\0') != std::string::npos) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kAnswer, generation, {}, std::move(sdp),
                       std::move(tracks));
}
std::optional<std::uint64_t> ReceiveWorker::Inspect(std::uint64_t generation) {
  return impl_->Submit(ReceiveJobKind::kSnapshot, generation, {}, {});
}
std::optional<std::uint64_t> ReceiveWorker::InspectVideo(
    std::uint64_t generation) {
  return impl_->Submit(ReceiveJobKind::kVideoSnapshot, generation, {}, {});
}
std::optional<std::uint64_t> ReceiveWorker::SetVideoScene(RenderScene scene) {
  if (!ValidVideoScene(scene)) {
    return std::nullopt;
  }
  const auto generation = scene.generation;
  return impl_->Submit(ReceiveJobKind::kSetVideoScene, generation, {}, {}, {},
                       std::move(scene));
}
std::optional<std::uint64_t> ReceiveWorker::PreparePath(
    std::uint64_t generation, MediaPathKind kind) {
  if (kind != MediaPathKind::kSfu && kind != MediaPathKind::kP2p) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kPreparePath, generation, {}, {}, {}, {},
                       PathInput{kind});
}
std::optional<std::uint64_t> ReceiveWorker::AnswerPath(
    std::uint64_t generation, std::uint64_t path, std::string sdp,
    std::vector<RemoteTrack> tracks) {
  if (path == 0 || tracks.size() > 64 || sdp.empty() ||
      sdp.size() > 128 * 1024 || sdp.find('\0') != std::string::npos) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kAnswerPath, generation, {},
                       std::move(sdp), std::move(tracks), {},
                       PathInput{MediaPathKind::kSfu, path});
}
std::optional<std::uint64_t> ReceiveWorker::SelectPath(std::uint64_t generation,
                                                       std::uint64_t path) {
  if (path == 0) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kSelectPath, generation, {}, {}, {}, {},
                       PathInput{MediaPathKind::kSfu, path});
}
std::optional<std::uint64_t> ReceiveWorker::RetirePath(std::uint64_t generation,
                                                       std::uint64_t path) {
  if (path == 0) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kRetirePath, generation, {}, {}, {}, {},
                       PathInput{MediaPathKind::kSfu, path});
}
std::optional<std::uint64_t> ReceiveWorker::CreatePeerOffer(
    std::uint64_t generation, std::uint64_t path, bool video) {
  if (path == 0) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kCreatePeerOffer, generation, {}, {}, {},
                       {}, PathInput{MediaPathKind::kP2p, path, video});
}
std::optional<std::uint64_t> ReceiveWorker::ApplyPeerAnswer(
    std::uint64_t generation, std::uint64_t path, std::string sdp,
    std::vector<RemoteTrack> tracks) {
  if (path == 0 || !ValidPeerSdp(sdp) || tracks.size() > 64) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kApplyPeerAnswer, generation, {},
                       std::move(sdp), std::move(tracks), {},
                       PathInput{MediaPathKind::kP2p, path});
}
std::optional<std::uint64_t> ReceiveWorker::AddPeerCandidate(
    std::uint64_t generation, std::uint64_t path, PeerCandidate candidate) {
  if (path == 0 || !ValidPeerCandidate(candidate)) {
    return std::nullopt;
  }
  PathInput input{MediaPathKind::kP2p, path};
  input.candidate = std::move(candidate);
  return impl_->Submit(ReceiveJobKind::kAddPeerCandidate, generation, {}, {},
                       {}, {}, std::move(input));
}
std::optional<std::uint64_t> ReceiveWorker::PollPeerEvents(
    std::uint64_t generation, std::uint64_t path) {
  if (path == 0) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kPollPeerEvents, generation, {}, {}, {},
                       {}, PathInput{MediaPathKind::kP2p, path});
}
std::optional<std::uint64_t> ReceiveWorker::UpdatePeerTracks(
    std::uint64_t generation, std::uint64_t path,
    std::vector<RemoteTrack> tracks) {
  if (path == 0 || tracks.size() > 64) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kUpdatePeerTracks, generation, {}, {},
                       std::move(tracks), {},
                       PathInput{MediaPathKind::kP2p, path});
}
std::optional<std::uint64_t> ReceiveWorker::InspectPath(
    std::uint64_t generation, std::uint64_t path) {
  if (path == 0) {
    return std::nullopt;
  }
  return impl_->Submit(ReceiveJobKind::kPathSnapshot, generation, {}, {}, {},
                       {}, PathInput{MediaPathKind::kSfu, path});
}
std::optional<std::uint64_t> ReceiveWorker::SuspendVideo(
    std::uint64_t generation, bool suspended) {
  return impl_->Submit(ReceiveJobKind::kSuspendVideo, generation, {}, {}, {},
                       {}, PathInput{MediaPathKind::kSfu, 0, suspended});
}
void ReceiveWorker::Close() {
  impl_->Close();
}
std::optional<std::uint64_t> ReceiveWorker::SetOutputGain(
    std::uint64_t generation, double gain) {
  if (!std::isfinite(gain) || gain < 0 || gain > 1) {
    return std::nullopt;
  }
  ReceiverOptions options;
  options.output.gain = gain;
  return impl_->Submit(ReceiveJobKind::kSetOutputGain, generation,
                       std::move(options), {});
}
bool ReceiveWorker::closed() const {
  return impl_->closed();
}
std::vector<ReceiveReply> ReceiveWorker::TakeReplies() {
  return impl_->TakeReplies();
}
}  // namespace rtc_client::media
