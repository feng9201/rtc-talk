// Copyright (c) 2026 rtc-rk-win contributors.
/** @file auto_coordinator.cpp
 *  @brief Serial media handover with delayed SFU ACK and bounded rollback.
 */
#include "auto_coordinator.h"
#include <algorithm>
#include <chrono>
#include <utility>
#include "remote_tracks.h"
#include "rtc_client/logging/logger.h"
#include "rtc_client/logging/video_startup.h"
namespace rtc_client::engine {
namespace app = application;
using Kind = media::ReceiveJobKind;
using Mode = app::MediaMode;
using Error = app::ErrorCode;
using Json = protocol::Json;
AutoCoordinator::AutoCoordinator(media::ReceiveWorker& worker,
                                 P2pCoordinator::Notify notify, Respond respond)
    : worker_(worker),
      p2p_(worker, std::move(notify)),
      respond_(std::move(respond)) {}
void AutoCoordinator::Arm(std::uint64_t connection, std::uint64_t generation,
                          std::string self, bool video,
                          std::chrono::milliseconds timeout,
                          app::MediaPreference preference) {
  Stop();
  connection_ = connection;
  generation_ = generation;
  self_ = std::move(self);
  video_ = video;
  preference_ = preference;
  timeout_ = std::min(timeout, std::chrono::milliseconds(5000));
  fatal_ = last_error_ = Error::kNone;
  actual_ = target_mode_ = Mode::kUnknown;
  armed_ = true;
  ArmPeer();
}
void AutoCoordinator::ArmPeer() {
  p2p_.Arm(connection_, generation_, self_, video_, timeout_, true);
}
void AutoCoordinator::CancelDeferredPeer() {
  if (!deferred_p2p_) {
    return;
  }
  // A deferred assignment has not issued media jobs or acquired a path.
  // Cancel its signaling ticket without changing the current SFU owner.
  deferred_p2p_ = false;
  p2p_.Stop();
  ArmPeer();
}
void AutoCoordinator::CommitSources(Time now) {
  for (const auto& track : job_tracks_) {
    if (track.kind != media::RemoteKind::kVideo) {
      continue;
    }
    const auto previous = std::find_if(
        sfu_tracks_.begin(), sfu_tracks_.end(), [&](const auto& value) {
          return value.mid == track.mid &&
                 value.producer_id == track.producer_id;
        });
    if ((previous == sfu_tracks_.end() && track.active) ||
        (previous != sfu_tracks_.end() && previous->active != track.active)) {
      logging::EmitVideoStage(track.active ? logging::VideoStage::kSourceOn
                                           : logging::VideoStage::kSourceOff,
                              generation_, 0, 0, track.mid);
    }
  }
  sfu_tracks_ = std::move(job_tracks_);
  MembersChanged(members_, now);
}
void AutoCoordinator::InitialPath(std::uint64_t path) {
  active_ = sfu_ = path;
}
void AutoCoordinator::Ack(const ServerRequest& request, bool ok, int code,
                          Json data) {
  if (!respond_ || !respond_(request, {ok, code, std::move(data)})) {
    fatal_ = Error::kNetwork;
  }
}
void AutoCoordinator::Begin(Mode target, Time now) {
  source_admission_deadline_.reset();
  ++revision_;
  target_mode_ = target;
  old_ = active_;
  target_path_ = target == Mode::kSfu ? sfu_ : p2p_.path();
  step_ = Step::kBlank;
  blank_ = !video_;
  empty_ = refresh_requested_ = refresh_sent_ = false;
  rolling_back_ = false;
  deadline_ = now + (target == Mode::kP2p ? std::chrono::milliseconds(10000)
                                          : timeout_);
  last_error_ = Error::kNone;
  logging::Emit(logging::Level::kInfo, "auto.begin",
                {{"sequence", revision_},
                 {"state", target == Mode::kP2p ? "p2p" : "sfu"}});
}
bool AutoCoordinator::BeginP2p(const Json& data,
                               const app::MembersSnapshot& members, Time now) {
  if (!p2p_.Begin(data, members, now)) {
    return false;
  }
  if (step_ == Step::kStable && actual_ == Mode::kSfu && job_) {
    deferred_p2p_ = true;
    return true;  // Finish the in-flight SFU update before changing its owner.
  }
  if (step_ != Step::kStable && target_mode_ == Mode::kSfu && !mode_request_) {
    deferred_p2p_ = true;
    return true;
  }
  if (step_ == Step::kStable && actual_ != Mode::kP2p) {
    Begin(Mode::kP2p, now);
  }
  return target_mode_ == Mode::kP2p || actual_ == Mode::kP2p;
}
bool AutoCoordinator::Joined(const Json& data,
                             const app::MembersSnapshot& members, Time now) {
  members_ = members;
  // A detached transport suspended polling, not an active negotiation.
  p2p_.ResumePolling(now);
  const auto mode = data.value("media_mode", std::string{});
  if (mode == "p2p") {
    if (preference_ == app::MediaPreference::kSfu) {
      return false;
    }
    return BeginP2p(data, members, now);
  }
  if (mode == "sfu") {
    if (actual_ == Mode::kP2p) {
      Begin(Mode::kSfu, now);
      return true;
    }
    actual_ = Mode::kSfu;
    return true;
  }
  return false;
}
void AutoCoordinator::Request(const ServerRequest& request,
                              const app::MembersSnapshot& members, Time now) {
  members_ = members;
  if (!armed_) {
    Ack(request, false, 487);
    return;
  }
  try {
    if (request.method == "room.mediaMode") {
      const auto mode = request.data.value(
          "mode", request.data.value("media_mode", std::string{}));
      if (mode == "p2p") {
        if (preference_ == app::MediaPreference::kSfu) {
          Ack(request, false, 488);
          return;
        }
        if (step_ != Step::kStable && target_mode_ != Mode::kP2p &&
            mode_request_) {
          Ack(request, false, 409);
          return;
        }
        Ack(request, BeginP2p(request.data, members, now), 400);
      } else if (mode == "sfu") {
        CancelDeferredPeer();
        if (mode_request_) {
          Ack(request, false, 409);
          return;
        }
        if (step_ == Step::kStable && actual_ == Mode::kSfu) {
          Ack(request, true);
          return;
        }
        if (step_ != Step::kStable) {
          mode_request_ = request;
          deferred_sfu_ = true;
          return;
        }
        mode_request_ = request;
        Begin(Mode::kSfu, now);
      } else {
        Ack(request, false, 400);
      }
    } else if (request.method == "sfu.offer") {
      if (offer_ || (step_ != Step::kStable && target_mode_ != Mode::kSfu)) {
        Ack(request, false, 486);
        return;
      }
      auto tracks = ParseRemoteTracks(request.data);
      logging::Emit(
          logging::Level::kInfo, "auto.offer",
          {{"sequence", revision_},
           {"operation", static_cast<unsigned>(step_)},
           {"ok", tracks.has_value()},
           {"count", tracks ? tracks->size() : 0},
           {"streams",
            tracks ? std::count_if(tracks->begin(), tracks->end(),
                                   [](const auto& track) {
                                     return track.source ==
                                            media::RemoteSource::kCamera;
                                   })
                   : 0},
           {"pending",
            tracks ? std::count_if(tracks->begin(), tracks->end(),
                                   [](const auto& track) {
                                     return track.source ==
                                            media::RemoteSource::kScreen;
                                   })
                   : 0}});
      if (!tracks || !request.data.contains("sdp") ||
          !request.data["sdp"].is_string()) {
        Ack(request, false, 400);
        return;
      }
      offer_ = request;
      if (step_ == Step::kStable) {
        if (actual_ == Mode::kP2p) {
          offer_.reset();
          Ack(request, false, 409);
          return;
        }
        if (actual_ != Mode::kSfu) {
          Begin(Mode::kSfu, now);
        }
      }
    } else {
      Ack(request, false, 501);
    }
  } catch (const Json::exception&) {
    Ack(request, false, 400);
  }
}
bool AutoCoordinator::Notification(const std::string& method, const Json& data,
                                   Time now) {
  if (preference_ == app::MediaPreference::kSfu &&
      method.rfind("p2p.", 0) == 0) {
    return true;
  }
  if (method == "p2p.close") {
    if (!p2p_.MatchesSession(data)) {
      return true;
    }
    if (deferred_p2p_ && actual_ == Mode::kSfu) {
      CancelDeferredPeer();
      return true;
    }
    if (actual_ == Mode::kSfu && target_mode_ == Mode::kP2p) {
      deferred_sfu_ = true;
      return true;
    }
    if (actual_ == Mode::kP2p && target_mode_ != Mode::kSfu) {
      // A peer left. Prepare an empty/new SFU receiver, not the strict failure
      // path.
      if (step_ == Step::kStable) {
        Begin(Mode::kSfu, now);
      } else {
        deferred_sfu_ = true;
      }
    }
    return true;
  }
  return p2p_.Notification(method, data, now);
}
void AutoCoordinator::MembersChanged(const app::MembersSnapshot& members,
                                     Time now) {
  members_ = members;
  const auto visible = VisibleTracks(sfu_tracks_);
  sources_dirty_ = !std::equal(
      visible.begin(), visible.end(), sfu_tracks_.begin(),
      [](const auto& a, const auto& b) { return a.active == b.active; });
  if (!sources_dirty_) {
    source_admission_deadline_.reset();
  }
  p2p_.MembersChanged(members, now);
}
std::vector<media::RemoteTrack> AutoCoordinator::VisibleTracks(
    std::vector<media::RemoteTrack> tracks) const {
  for (auto& track : tracks) {
    if (track.kind != media::RemoteKind::kVideo) {
      continue;
    }
    const auto member =
        std::find_if(members_.members.begin(), members_.members.end(),
                     [&](const auto& value) { return value.uid == track.uid; });
    track.active = member == members_.members.end()
                       ? !members_.ready
                       : (track.source == media::RemoteSource::kScreen
                              ? member->screen
                              : member->camera) != false;
  }
  return tracks;
}
bool AutoCoordinator::invalidated() const {
  return step_ != Step::kStable || p2p_.video_invalidated();
}
bool AutoCoordinator::needs_blank() const {
  return (step_ == Step::kBlank && !blank_) ||
         (step_ == Step::kStable && p2p_.needs_video_blank());
}
void AutoCoordinator::Blanked() {
  if (step_ == Step::kBlank) {
    blank_ = true;
  } else if (step_ == Step::kStable) {
    p2p_.VideoBlanked();
  }
}
bool AutoCoordinator::Start(std::optional<std::uint64_t> id, Kind kind,
                            std::uint64_t path, Time now) {
  if (!id) {
    return false;
  }
  job_ = Job{*id, path, kind, now + timeout_};
  return true;
}
void AutoCoordinator::Abort(Error error) {
  if (rolling_back_) {
    fatal_ = error;
    return;
  }
  last_error_ = error;
  if (mode_request_) {
    Ack(*mode_request_, false, error == Error::kTimeout ? 504 : 500);
    mode_request_.reset();
  }
  if (offer_) {
    Ack(*offer_, false, 488);
    offer_.reset();
  }
  if (active_ == 0) {
    fatal_ = error;
    return;
  }
  if (target_mode_ == Mode::kP2p) {
    target_path_ = p2p_.path();
    p2p_.Stop();
  }
  snapshot_.reset();
  refresh_requested_ = refresh_sent_ = false;
  deadline_ = std::chrono::steady_clock::now() + timeout_;
  step_ = Step::kRollback;
  rolling_back_ = true;
}
void AutoCoordinator::Finish() {
  if (offer_ && actual_ == Mode::kSfu && !rolling_back_) {
    // A subscription update may arrive after the previous answer ACK, while
    // its display handover is still retiring or resuming. Drain it before
    // acknowledging the enclosing mode transaction.
    const auto deadline = deadline_;
    Begin(Mode::kSfu, std::chrono::steady_clock::now());
    if (mode_request_) {
      deadline_ = deadline;
    }
    return;
  }
  if (deferred_p2p_) {
    deferred_p2p_ = false;
    Begin(Mode::kP2p, std::chrono::steady_clock::now());
    return;
  }
  if (deferred_sfu_ && actual_ != Mode::kSfu) {
    deferred_sfu_ = false;
    Begin(Mode::kSfu, std::chrono::steady_clock::now());
    return;
  }
  deferred_sfu_ = false;
  if (actual_ == Mode::kSfu && !p2p_.assigned()) {
    ArmPeer();
  }
  step_ = Step::kStable;
  rolling_back_ = false;
  target_mode_ = actual_;
  blank_ = false;
  refresh_requested_ = refresh_sent_ = false;
  if (mode_request_) {
    Ack(*mode_request_, true);
    mode_request_.reset();
  }
  logging::Emit(logging::Level::kInfo, "auto.active",
                {{"sequence", revision_},
                 {"state", actual_ == Mode::kP2p ? "p2p" : "sfu"},
                 {"code", static_cast<int>(last_error_)}});
}
bool AutoCoordinator::Reply(const media::ReceiveReply& reply, Time now) {
  if (!armed_ || reply.generation != generation_) {
    return false;
  }
  if (p2p_.Reply(reply, now)) {
    if (reply.kind == Kind::kUpdatePeerTracks &&
        reply.error == media::ReceiveError::kNone) {
      snapshot_ = reply.snapshot;
    }
    return true;
  }
  if (!job_ || job_->id != reply.job || job_->kind != reply.kind ||
      (job_->kind != Kind::kPreparePath && job_->path != reply.path)) {
    return false;
  }
  const auto job = *job_;
  job_.reset();
  if (rolling_back_ && now >= deadline_) {
    fatal_ = Error::kTimeout;
    return true;
  }
  if (reply.cancelled || reply.kind != job.kind ||
      (job.kind != Kind::kPreparePath && reply.path != job.path) ||
      now >= job.deadline || reply.error != media::ReceiveError::kNone) {
    logging::Emit(logging::Level::kError, "auto.failed",
                  {{"operation", static_cast<unsigned>(job.kind)},
                   {"state", std::to_string(static_cast<unsigned>(step_))},
                   {"code", static_cast<int>(reply.error)},
                   {"ok", !reply.cancelled},
                   {"sequence", revision_}});
    if (job.kind == Kind::kSelectPath || job.kind == Kind::kRetirePath ||
        job.kind == Kind::kSuspendVideo) {
      fatal_ =
          Error::kInternal;  // Never resume an unknown display lease owner.
    } else {
      Abort(now >= job.deadline || reply.error == media::ReceiveError::kTimeout
                ? Error::kTimeout
                : reply.error == media::ReceiveError::kNetwork
                      ? Error::kNetwork
                      : Error::kInternal);
    }
    return true;
  }
  switch (job.kind) {
    case Kind::kSuspendVideo:
      if (step_ == Step::kSuspend) {
        if (target_mode_ == Mode::kSfu && actual_ == Mode::kP2p) {
          refresh_requested_ = true;
        }
        if (sfu_ == 0) {
          fatal_ = Error::kInternal;
        } else {
          step_ = Step::kNegotiate;
        }
      } else {
        Finish();
      }
      break;
    case Kind::kPreparePath:
      sfu_ = target_path_ = reply.path;
      if (sfu_ == 0) {
        Abort(Error::kInternal);
      } else {
        refresh_requested_ = true;
        step_ = Step::kNegotiate;
      }
      break;
    case Kind::kAnswerPath:
      if (!offer_ || reply.sdp.empty()) {
        Abort(Error::kProtocol);
      } else {
        Ack(*offer_, true, 0, {{"sdp", reply.sdp}});
        offer_.reset();
        CommitSources(now);
        if (step_ == Step::kStable) {
          snapshot_ = reply.snapshot;
          if (deferred_p2p_) {
            Finish();
          }
        } else {
          step_ = Step::kInspect;
        }
      }
      break;
    case Kind::kUpdatePeerTracks:
      logging::Emit(
          logging::Level::kInfo, "auto.sources",
          {{"count", job_tracks_.size()},
           {"operation", static_cast<unsigned>(step_)},
           {"elapsed_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                              now - (job.deadline - timeout_))
                              .count()}});
      CommitSources(now);
      if (step_ == Step::kStable) {
        snapshot_ = reply.snapshot;
        if (deferred_p2p_) {
          Finish();
        }
      } else {
        step_ = Step::kInspect;
      }
      break;
    case Kind::kPathSnapshot:
      if (step_ == Step::kRollback) {
        if (actual_ == Mode::kP2p && !reply.snapshot.connected) {
          fatal_ = Error::kNetwork;
          break;
        }
        snapshot_ = reply.snapshot;
        target_mode_ = actual_;
        step_ = Step::kResume;
        break;
      }
      if (reply.snapshot.connected ||
          (empty_ && reply.snapshot.audio_tracks == 0 &&
           reply.snapshot.video.tracks.empty())) {
        snapshot_ = reply.snapshot;
        step_ = Step::kSelect;
      }
      next_inspect_ = now + std::chrono::milliseconds(50);
      break;
    case Kind::kSelectPath:
      if (reply.active_path != target_path_ ||
          (target_mode_ == Mode::kP2p && !p2p_.Selected(now))) {
        fatal_ = Error::kInternal;
      } else {
        active_ = target_path_;
        actual_ = target_mode_;
        step_ = Step::kRetire;
        if (actual_ == Mode::kSfu) {
          p2p_.Stop();
        }
      }
      break;
    case Kind::kRetirePath:
      if (job.path == sfu_) {
        sfu_ = 0;
      }
      if (step_ == Step::kRollback) {
        if (job.path == target_path_) {
          target_path_ = 0;
        }
      } else {
        old_ = 0;
        step_ = Step::kResume;
      }
      break;
    default:
      fatal_ = Error::kInternal;
      break;
  }
  return true;
}
void AutoCoordinator::Tick(Time now) {
  if (!armed_ || fatal_ != Error::kNone) {
    return;
  }
  if (rolling_back_ && now >= deadline_) {
    fatal_ = Error::kTimeout;
    return;
  }
  if (job_) {
    if (now >= job_->deadline) {
      fatal_ = Error::kTimeout;
    }
    return;
  }
  if (step_ == Step::kStable && actual_ == Mode::kSfu && offer_) {
    auto tracks = ParseRemoteTracks(offer_->data);
    if (!tracks) {
      Ack(*offer_, false, 400);
      offer_.reset();
      return;
    }
    job_tracks_ = VisibleTracks(std::move(*tracks));
    if (!Start(worker_.AnswerPath(generation_, sfu_,
                                  offer_->data.at("sdp").get<std::string>(),
                                  job_tracks_),
               Kind::kAnswerPath, sfu_, now)) {
      Ack(*offer_, false, 486);
      offer_.reset();
    }
    return;
  }
  if (step_ == Step::kStable && actual_ == Mode::kSfu && sources_dirty_) {
    if (source_admission_deadline_ && now >= *source_admission_deadline_) {
      fatal_ = Error::kCapacity;
      return;
    }
    job_tracks_ = VisibleTracks(sfu_tracks_);
    if (Start(worker_.UpdatePeerTracks(generation_, sfu_, job_tracks_),
              Kind::kUpdatePeerTracks, sfu_, now)) {
      source_admission_deadline_.reset();
    } else if (!source_admission_deadline_) {
      source_admission_deadline_ = now + timeout_;
      logging::Emit(
          logging::Level::kWarning, "auto.capacity",
          {{"operation", static_cast<unsigned>(Kind::kUpdatePeerTracks)},
           {"count", job_tracks_.size()}});
    }
    return;
  }
  if (deferred_sfu_ && target_mode_ == Mode::kP2p && actual_ != Mode::kP2p) {
    if (p2p_.busy()) {
      // Consume the owner job first: a pending PreparePath can allocate a
      // path whose id is only known in its reply. Stopping early loses it.
      p2p_.Tick(now);
      if (p2p_.error() != Error::kNone) {
        fatal_ = p2p_.error();
      }
      return;
    }
    auto request = std::move(mode_request_);
    mode_request_.reset();
    Abort(Error::kCancelled);
    mode_request_ = std::move(request);
    deferred_sfu_ = false;
  }
  if (step_ != Step::kStable && now >= deadline_) {
    if (rolling_back_) {
      fatal_ = Error::kTimeout;
      return;
    }
    Abort(Error::kTimeout);
  }
  if (step_ == Step::kStable ||
      (step_ == Step::kNegotiate && target_mode_ == Mode::kP2p)) {
    p2p_.Tick(now);
    if (p2p_.error() != Error::kNone) {
      // Keep healthy SFU while reporting P2P failure to server.
      if (actual_ == Mode::kP2p) {
        Begin(Mode::kSfu, now);
      } else {
        Abort(p2p_.error());
      }
    }
  }
  if (step_ == Step::kBlank) {
    if (blank_) {
      step_ = Step::kSuspend;
    }
  }
  switch (step_) {
    case Step::kSuspend:
      Start(worker_.SuspendVideo(generation_, true), Kind::kSuspendVideo, 0,
            now);
      break;
    case Step::kPrepare:
      fatal_ = Error::kInternal;  // SFU transport must survive P2P handover.
      break;
    case Step::kNegotiate:
      if (target_mode_ == Mode::kP2p) {
        target_path_ = p2p_.path();
        if (p2p_.Ready()) {
          step_ = Step::kInspect;
        }
      } else if (offer_) {
        auto tracks = ParseRemoteTracks(offer_->data);
        if (!tracks) {
          Abort(Error::kProtocol);
        } else {
          job_tracks_ = VisibleTracks(std::move(*tracks));
          Start(worker_.AnswerPath(generation_, sfu_,
                                   offer_->data.at("sdp").get<std::string>(),
                                   job_tracks_),
                Kind::kAnswerPath, sfu_, now);
        }
      } else if (sources_dirty_) {
        job_tracks_ = VisibleTracks(sfu_tracks_);
        Start(worker_.UpdatePeerTracks(generation_, sfu_, job_tracks_),
              Kind::kUpdatePeerTracks, sfu_, now);
      } else if (empty_ || (refresh_sent_ && !refresh_requested_ &&
                            now >= refresh_grace_)) {
        // No pending SDP: a receive-only endpoint may be ready with no current
        // subscriptions. This is not RTP/frame readiness; later offers still
        // pass through the same transaction and presentation barriers.
        empty_ = true;
        step_ = Step::kInspect;
      }
      break;
    case Step::kInspect:
      if (now >= next_inspect_) {
        Start(worker_.InspectPath(generation_, target_path_),
              Kind::kPathSnapshot, target_path_, now);
      }
      break;
    case Step::kSelect:
      if (!p2p_.busy()) {
        Start(worker_.SelectPath(generation_, target_path_), Kind::kSelectPath,
              target_path_, now);
      }
      break;
    case Step::kRetire:
      if (actual_ == Mode::kP2p && old_ == sfu_) {
        // Keep the SFU PC/DTLS association. Only its decoder pools are drained;
        // SSRC routing prevents an inactive path from reopening them.
        old_ = 0;
        step_ = Step::kResume;
      } else if (old_ != 0 && old_ != active_) {
        Start(worker_.RetirePath(generation_, old_), Kind::kRetirePath, old_,
              now);
      } else {
        step_ = Step::kResume;
      }
      break;
    case Step::kResume:
      Start(worker_.SuspendVideo(generation_, false), Kind::kSuspendVideo, 0,
            now);
      break;
    case Step::kRollback:
      if (target_path_ != 0 && target_path_ != active_ &&
          target_path_ != sfu_) {
        Start(worker_.RetirePath(generation_, target_path_), Kind::kRetirePath,
              target_path_, now);
      } else {
        if (target_mode_ == Mode::kP2p) {
          ArmPeer();
        }
        Start(worker_.InspectPath(generation_, active_), Kind::kPathSnapshot,
              active_, now);
      }
      break;
    case Step::kBlank:
    case Step::kStable:
      break;
  }
}
void AutoCoordinator::RefreshResult(std::uint64_t revision, bool ok,
                                    bool empty) {
  if (!armed_ || revision != revision_ || !refresh_requested_) {
    return;
  }
  if (!ok) {
    Abort(Error::kProtocol);
  } else {
    refresh_requested_ = false;
    empty_ = empty;
    refresh_grace_ =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(250);
  }
}
std::optional<media::ReceiveSnapshot> AutoCoordinator::TakeSnapshot() {
  auto result = std::move(snapshot_);
  snapshot_.reset();
  return result;
}
void AutoCoordinator::Stop() {
  if (mode_request_) {
    Ack(*mode_request_, false, 487);
  }
  if (offer_) {
    Ack(*offer_, false, 487);
  }
  p2p_.Stop();
  members_ = {};
  sfu_tracks_.clear();
  job_tracks_.clear();
  sources_dirty_ = false;
  armed_ = false;
  ++revision_;
  mode_request_.reset();
  offer_.reset();
  job_.reset();
  snapshot_.reset();
  source_admission_deadline_.reset();
  active_ = sfu_ = target_path_ = old_ = 0;
  step_ = Step::kStable;
  deferred_sfu_ = deferred_p2p_ = false;
  actual_ = target_mode_ = Mode::kUnknown;
}
}  // namespace rtc_client::engine
