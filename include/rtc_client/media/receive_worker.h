// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receive_worker.h
 *  @brief Bounded owner-thread media jobs; close acknowledges real destruction.
 */
#ifndef RTC_RK_CLIENT_MEDIA_RECEIVE_WORKER_H_
#define RTC_RK_CLIENT_MEDIA_RECEIVE_WORKER_H_

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rtc_client/media/receiver.h"

namespace rtc_client::media {
using ReceiverFactory = std::function<std::unique_ptr<AudioReceiver>(
    const ReceiverOptions&, ReceiveError*)>;
enum class ReceiveJobKind {
  kInitialize,
  kAnswer,
  kSnapshot,
  kSetOutputGain,
  kSetVideoScene,
  kPreparePath,
  kAnswerPath,
  kSelectPath,
  kRetirePath,
  kCreatePeerOffer,
  kApplyPeerAnswer,
  kAddPeerCandidate,
  kPollPeerEvents,
  kUpdatePeerTracks,
  kPathSnapshot,
  kSuspendVideo,
  kVideoSnapshot
};
struct ReceiveReply {
  std::uint64_t job = 0;
  std::uint64_t generation = 0;
  ReceiveJobKind kind = ReceiveJobKind::kInitialize;
  ReceiveError error = ReceiveError::kNone;
  std::string sdp;
  ReceiveSnapshot snapshot;
  std::uint64_t scene_revision = 0;
  std::uint64_t path = 0;
  std::uint64_t active_path = 0;  // Actual committed path after this job.
  PeerEvents peer_events;
  bool cancelled = false;
};

/** Public methods are thread-safe, except exclusive destruction. Accepted jobs
 * reserve capacity until replies are consumed, including cancelled jobs.
 * Close is reserved even when full. closed() means the backend destructor has
 * returned and queued jobs are cancelled, not merely that close was requested.
 * A new generation may initialize only after close and consuming old replies.
 */
class ReceiveWorker final {
 public:
  static std::unique_ptr<ReceiveWorker> Create(ReceiverFactory factory,
                                               std::size_t capacity = 4);
  ~ReceiveWorker();
  ReceiveWorker(const ReceiveWorker&) = delete;
  ReceiveWorker& operator=(const ReceiveWorker&) = delete;
  ReceiveWorker(ReceiveWorker&&) = delete;
  ReceiveWorker& operator=(ReceiveWorker&&) = delete;
  std::optional<std::uint64_t> Initialize(std::uint64_t generation,
                                          ReceiverOptions options);
  std::optional<std::uint64_t> Answer(std::uint64_t generation, std::string sdp,
                                      std::vector<RemoteTrack> tracks = {});
  std::optional<std::uint64_t> Inspect(std::uint64_t generation);
  // Cached display/sink metadata only; never invokes SDK GetStats.
  std::optional<std::uint64_t> InspectVideo(std::uint64_t generation);
  std::optional<std::uint64_t> SetOutputGain(std::uint64_t generation,
                                             double gain);
  // Shares the existing bounded queue and generation/close barriers. Caller
  // restores Qt placeholders before admission; retry after queue backpressure.
  std::optional<std::uint64_t> SetVideoScene(RenderScene scene);
  std::optional<std::uint64_t> PreparePath(std::uint64_t generation,
                                           MediaPathKind kind);
  std::optional<std::uint64_t> AnswerPath(std::uint64_t generation,
                                          std::uint64_t path, std::string sdp,
                                          std::vector<RemoteTrack> tracks = {});
  std::optional<std::uint64_t> SelectPath(std::uint64_t generation,
                                          std::uint64_t path);
  std::optional<std::uint64_t> RetirePath(std::uint64_t generation,
                                          std::uint64_t path);
  std::optional<std::uint64_t> CreatePeerOffer(std::uint64_t generation,
                                               std::uint64_t path, bool video);
  std::optional<std::uint64_t> ApplyPeerAnswer(
      std::uint64_t generation, std::uint64_t path, std::string sdp,
      std::vector<RemoteTrack> tracks = {});
  std::optional<std::uint64_t> AddPeerCandidate(std::uint64_t generation,
                                                std::uint64_t path,
                                                PeerCandidate candidate);
  std::optional<std::uint64_t> PollPeerEvents(std::uint64_t generation,
                                              std::uint64_t path);
  std::optional<std::uint64_t> UpdatePeerTracks(
      std::uint64_t generation, std::uint64_t path,
      std::vector<RemoteTrack> tracks);
  // Inspect a prepared target without selecting it or muting the active path.
  std::optional<std::uint64_t> InspectPath(std::uint64_t generation,
                                           std::uint64_t path);
  std::optional<std::uint64_t> SuspendVideo(std::uint64_t generation,
                                            bool suspended);
  void Close();
  bool closed() const;
  std::vector<ReceiveReply> TakeReplies();

 private:
  class Impl;
  explicit ReceiveWorker(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_RECEIVE_WORKER_H_
