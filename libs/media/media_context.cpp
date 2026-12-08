// Copyright (c) 2026 rtc-rk-win contributors.
/** @file media_context.cpp
 *  @brief Typed prepared-path lifecycle; keeps device ownership in one factory.
 */
#include "rtc_client/media/media_context.h"
#include <limits>
#include <utility>
namespace rtc_client::media {
MediaContext::MediaContext(MediaPathFactory factory)
    : factory_(std::move(factory)) {}
MediaContext::~MediaContext() = default;
MediaPath* MediaContext::Active() {
  const auto found = paths_.find(active_);
  return found == paths_.end() ? nullptr : found->second.get();
}
PreparedPath MediaContext::PreparePath(MediaPathKind kind) {
  if (!factory_ || paths_.size() >= 2 ||
      next_ == std::numeric_limits<std::uint64_t>::max() ||
      (kind != MediaPathKind::kSfu && kind != MediaPathKind::kP2p)) {
    return {};
  }
  ReceiveError error = ReceiveError::kInternal;
  auto path = factory_(kind, &error);
  if (!path || error != ReceiveError::kNone) {
    return {error == ReceiveError::kNone ? ReceiveError::kInternal : error, 0};
  }
  const auto id = ++next_;
  paths_.emplace(id, std::move(path));
  return {ReceiveError::kNone, id};
}
ReceiveError MediaContext::SelectPath(std::uint64_t path) {
  const auto found = paths_.find(path);
  if (found == paths_.end()) {
    return ReceiveError::kInvalidArgument;
  }
  if (path == active_) {
    return ReceiveError::kNone;
  }
  if (active_ != 0) {
    pending_drain_ = active_;
  }
  active_ = 0;
  if (pending_drain_ != 0) {
    error_ = paths_.at(pending_drain_)->Deactivate();
    if (error_ != ReceiveError::kNone) {
      return error_;
    }
    pending_drain_ = 0;
  }
  pending_drain_ = path;  // Even a partial Activate must be drained on retry.
  error_ = found->second->Activate();
  if (error_ == ReceiveError::kNone) {
    active_ = path;
    pending_drain_ = 0;
  }
  return error_;
}
ReceiveError MediaContext::RetirePath(std::uint64_t path) {
  const auto found = paths_.find(path);
  if (found == paths_.end()) {
    return ReceiveError::kInvalidArgument;
  }
  if (active_ == path) {
    active_ = 0;
    pending_drain_ = path;
  }
  const auto error = found->second->Deactivate();
  if (error != ReceiveError::kNone) {
    if (pending_drain_ == 0) {
      pending_drain_ = path;
    }
    error_ = error;
    return error;
  }
  if (pending_drain_ == path) {
    pending_drain_ = 0;
  }
  paths_.erase(found);
  return ReceiveError::kNone;
}
ReceiveAnswer MediaContext::AnswerPath(std::uint64_t path,
                                       const std::string& offer,
                                       const std::vector<RemoteTrack>& tracks) {
  const auto found = paths_.find(path);
  return found == paths_.end()
             ? ReceiveAnswer{ReceiveError::kInvalidArgument, {}}
             : found->second->AnswerWithTracks(offer, tracks);
}
ReceiveAnswer MediaContext::CreateOfferPath(std::uint64_t path, bool video) {
  const auto found = paths_.find(path);
  return found == paths_.end()
             ? ReceiveAnswer{ReceiveError::kInvalidArgument, {}}
             : found->second->CreatePeerOffer(video);
}
ReceiveError MediaContext::ApplyAnswerPath(
    std::uint64_t path, const std::string& sdp,
    const std::vector<RemoteTrack>& tracks) {
  const auto found = paths_.find(path);
  return found == paths_.end() ? ReceiveError::kInvalidArgument
                               : found->second->ApplyPeerAnswer(sdp, tracks);
}
ReceiveError MediaContext::UpdateTracksPath(
    std::uint64_t path, const std::vector<RemoteTrack>& tracks) {
  const auto found = paths_.find(path);
  return found == paths_.end() ? ReceiveError::kInvalidArgument
                               : found->second->UpdatePeerTracks(tracks);
}
ReceiveError MediaContext::AddCandidatePath(std::uint64_t path,
                                            const PeerCandidate& candidate) {
  const auto found = paths_.find(path);
  return found == paths_.end() ? ReceiveError::kInvalidArgument
                               : found->second->AddPeerCandidate(candidate);
}
PeerEvents MediaContext::TakePathEvents(std::uint64_t path) {
  const auto found = paths_.find(path);
  return found == paths_.end() ? PeerEvents{{}, true}
                               : found->second->TakePeerEvents();
}
ReceiveError MediaContext::SuspendVideo(bool suspended) {
  return paths_.empty() ? ReceiveError::kInternal
                        : paths_.begin()->second->SuspendVideo(suspended);
}
ReceiveSnapshot MediaContext::SnapshotPath(std::uint64_t path) {
  const auto found = paths_.find(path);
  if (found != paths_.end()) {
    return found->second->snapshot();
  }
  ReceiveSnapshot result;
  result.error = ReceiveError::kInvalidArgument;
  return result;
}
ReceiveAnswer MediaContext::Answer(const std::string& offer) {
  return AnswerWithTracks(offer, {});
}
ReceiveAnswer MediaContext::AnswerWithTracks(
    const std::string& offer, const std::vector<RemoteTrack>& tracks) {
  return Active() ? Active()->AnswerWithTracks(offer, tracks)
                  : ReceiveAnswer{ReceiveError::kInternal, {}};
}
ReceiveError MediaContext::SetVideoScene(const RenderScene& scene) {
  return Active() ? Active()->SetVideoScene(scene) : ReceiveError::kInternal;
}
VideoReceiveStatus MediaContext::video_status() {
  return Active() ? Active()->video_status() : VideoReceiveStatus{};
}
ReceiveSnapshot MediaContext::snapshot() {
  if (Active()) {
    return Active()->snapshot();
  }
  ReceiveSnapshot result;
  result.error =
      error_ == ReceiveError::kNone ? ReceiveError::kInternal : error_;
  return result;
}
ReceiveError MediaContext::SetOutputGain(double gain) {
  // Master gain is a host operation, including while a failed handover is
  // muted.
  return paths_.empty() ? ReceiveError::kInternal
                        : paths_.begin()->second->SetOutputGain(gain);
}
}  // namespace rtc_client::media
