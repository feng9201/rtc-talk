// Copyright (c) 2026 rtc-rk-win contributors.
/** @file media_context.h
 *  @brief One owner-thread media context with bounded prepared paths.
 */
#ifndef RTC_RK_CLIENT_MEDIA_MEDIA_CONTEXT_H_
#define RTC_RK_CLIENT_MEDIA_MEDIA_CONTEXT_H_
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include "rtc_client/media/receiver.h"
namespace rtc_client::media {
/** Adapter path: starts muted without display ownership. Activate claims
 * display then audio; Deactivate mutes, removes sinks and drains the scene.
 * Failure to drain must retain display ownership and prohibit a new claim.
 */
class MediaPath : public AudioReceiver {
 public:
  virtual ReceiveAnswer CreatePeerOffer(bool) {
    return {ReceiveError::kInvalidArgument, {}};
  }
  virtual ReceiveError ApplyPeerAnswer(const std::string&,
                                       const std::vector<RemoteTrack>&) {
    return ReceiveError::kInvalidArgument;
  }
  // Refresh negotiated visibility on SFU/P2P; identities must remain unchanged.
  virtual ReceiveError UpdatePeerTracks(const std::vector<RemoteTrack>&) {
    return ReceiveError::kInvalidArgument;
  }
  virtual ReceiveError AddPeerCandidate(const PeerCandidate&) {
    return ReceiveError::kInvalidArgument;
  }
  virtual PeerEvents TakePeerEvents() { return {}; }
  virtual ReceiveError Activate() = 0;
  virtual ReceiveError Deactivate() = 0;
};
using MediaPathFactory =
    std::function<std::unique_ptr<MediaPath>(MediaPathKind, ReceiveError*)>;
/** No SDK, device creation or protocol. Factory closes over exactly one host.
 * Every operation and destruction runs on the ReceiveWorker owner thread.
 * Failed handover is fail-closed; restore requires an explicit SelectPath.
 */
class MediaContext final : public AudioReceiver {
 public:
  explicit MediaContext(MediaPathFactory factory);
  ~MediaContext() override;
  std::uint64_t active_path() const override { return active_; }
  PreparedPath PreparePath(MediaPathKind kind) override;
  ReceiveError SelectPath(std::uint64_t path) override;
  ReceiveSnapshot SnapshotPath(std::uint64_t path) override;
  ReceiveError SuspendVideo(bool suspended) override;
  ReceiveError RetirePath(std::uint64_t path) override;
  ReceiveAnswer AnswerPath(std::uint64_t path, const std::string& offer,
                           const std::vector<RemoteTrack>& tracks) override;
  ReceiveAnswer CreateOfferPath(std::uint64_t path, bool video) override;
  ReceiveError ApplyAnswerPath(std::uint64_t path, const std::string& sdp,
                               const std::vector<RemoteTrack>& tracks) override;
  ReceiveError UpdateTracksPath(
      std::uint64_t path, const std::vector<RemoteTrack>& tracks) override;
  ReceiveError AddCandidatePath(std::uint64_t path,
                                const PeerCandidate& candidate) override;
  PeerEvents TakePathEvents(std::uint64_t path) override;
  ReceiveAnswer Answer(const std::string& offer) override;
  ReceiveAnswer AnswerWithTracks(
      const std::string& offer,
      const std::vector<RemoteTrack>& tracks) override;
  ReceiveError SetVideoScene(const RenderScene& scene) override;
  VideoReceiveStatus video_status() override;
  ReceiveSnapshot snapshot() override;
  ReceiveError SetOutputGain(double gain) override;

 private:
  MediaPath* Active();
  MediaPathFactory factory_;
  std::map<std::uint64_t, std::unique_ptr<MediaPath>> paths_;
  std::uint64_t next_ = 0, active_ = 0, pending_drain_ = 0;
  ReceiveError error_ = ReceiveError::kNone;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_MEDIA_CONTEXT_H_
