// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_coordinator.cpp
 *  @brief Bounded room signaling/owner-job bridge with explicit failure paths.
 */
#include "p2p_coordinator.h"
#include <algorithm>
#include <limits>
#include <utility>
#include "rtc_client/logging/logger.h"
namespace rtc_client::engine {
namespace app = application;
namespace {
using Json = protocol::Json;
bool Text(const Json& object, const char* key, std::size_t limit,
          bool empty = false) {
  if (!object.is_object()) {
    return false;
  }
  const auto value = object.find(key);
  if (value == object.end() || !value->is_string()) {
    return false;
  }
  const auto& text = value->get_ref<const std::string&>();
  return (empty || !text.empty()) && text.size() <= limit &&
         std::none_of(text.begin(), text.end(), [](unsigned char byte) {
           return byte < 0x20 || byte == 0x7f;
         });
}
bool Sdp(const Json& data) {
  return data.is_object() && data.contains("sdp") && data["sdp"].is_string() &&
         media::ValidPeerSdp(data["sdp"].get_ref<const std::string&>());
}
std::optional<media::PeerCandidate> Candidate(const Json& data) {
  if (!Text(data, "candidate", media::kMaxPeerCandidateBytes, true)) {
    return std::nullopt;
  }
  media::PeerCandidate value;
  value.candidate = data["candidate"].get<std::string>();
  if (data.contains("sdp_mid")) {
    if (!Text(data, "sdp_mid", 32, true)) {
      return std::nullopt;
    }
    value.mid = data["sdp_mid"].get<std::string>();
  }
  if (data.contains("sdp_mline_index")) {
    const auto& index = data["sdp_mline_index"];
    if (!index.is_number_integer()) {
      return std::nullopt;
    }
    if (index.is_number_unsigned()) {
      if (index.get<std::uint64_t>() > 31) {
        return std::nullopt;
      }
    } else if (index.get<std::int64_t>() < 0 ||
               index.get<std::int64_t>() > 31) {
      return std::nullopt;
    }
    value.mline_index = index.get<std::int32_t>();
  }
  return media::ValidPeerCandidate(value)
             ? std::optional<media::PeerCandidate>{std::move(value)}
             : std::nullopt;
}
app::ErrorCode MediaError(media::ReceiveError error) {
  if (error == media::ReceiveError::kTimeout) {
    return app::ErrorCode::kTimeout;
  }
  if (error == media::ReceiveError::kNetwork) {
    return app::ErrorCode::kNetwork;
  }
  if (error == media::ReceiveError::kSdp ||
      error == media::ReceiveError::kInvalidArgument) {
    return app::ErrorCode::kProtocol;
  }
  return app::ErrorCode::kInternal;
}
const char* IcePath(media::PeerIcePath path) {
  switch (path) {
    case media::PeerIcePath::kHost:
      return "host";
    case media::PeerIcePath::kSrflx:
      return "srflx";
    case media::PeerIcePath::kRelay:
      return "relay";
    case media::PeerIcePath::kUnknown:
      return "";
  }
  return "";
}
}  // namespace
P2pCoordinator::P2pCoordinator(media::ReceiveWorker& worker, Notify notify)
    : worker_(worker), notify_(std::move(notify)) {}
void P2pCoordinator::Arm(std::uint64_t connection, std::uint64_t media,
                         std::string self, bool video,
                         std::chrono::milliseconds timeout, bool managed) {
  Stop();
  connection_ = connection;
  media_ = media;
  self_ = std::move(self);
  video_ = video;
  timeout_ = timeout;
  managed_ = managed;
  armed_ = true;
  error_ = app::ErrorCode::kNone;
}
std::vector<media::RemoteTrack> P2pCoordinator::Routes(
    const app::MembersSnapshot& members) const {
  std::vector<media::RemoteTrack> result;
  if (!assignment_.video) {
    return result;
  }
  const auto peer = std::find_if(
      members.members.begin(), members.members.end(),
      [this](const auto& member) { return member.uid == assignment_.peer; });
  for (int index = 1; index <= 2; ++index) {
    const bool screen = index == 2;
    const bool active = peer != members.members.end() &&
                        (screen ? peer->screen : peer->camera) != false;
    const auto identity =
        "p2p:" + assignment_.session + ":" + std::to_string(index);
    result.push_back(
        {std::to_string(index), identity, identity, assignment_.peer,
         media::RemoteKind::kVideo,
         screen ? media::RemoteSource::kScreen : media::RemoteSource::kCamera,
         active});
  }
  return result;
}
bool P2pCoordinator::Ready() const {
  return ticket_ && !job_ && remote_ready_ && connected_ &&
         ice_path_ != media::PeerIcePath::kUnknown &&
         routes_revision_ == applied_routes_ && error_ == app::ErrorCode::kNone;
}
bool P2pCoordinator::Selected(Time now) {
  if (!Ready() || !session_.Connected(*ticket_, ice_path_, now)) {
    return false;
  }
  selected_ = true;
  SendState("connected");
  return error_ == app::ErrorCode::kNone;
}
bool P2pCoordinator::MatchesSession(const Json& data) const {
  return ticket_ && MatchedWire(data, false);
}
bool P2pCoordinator::Begin(const Json& data,
                           const app::MembersSnapshot& members, Time now) {
  try {
    if (!armed_ || error_ != app::ErrorCode::kNone || !data.is_object() ||
        !data.contains("p2p")) {
      return false;
    }
    const auto& p2p = data["p2p"];
    if (!Text(p2p, "session", 64) || !Text(p2p, "peer", 64) ||
        !Text(p2p, "role", 16) ||
        (data.contains("p2p_video") && !data["p2p_video"].is_boolean())) {
      return false;
    }
    app::P2pAssignment assignment;
    assignment.generation = connection_;
    assignment.session = p2p["session"].get<std::string>();
    assignment.peer = p2p["peer"].get<std::string>();
    if (assignment.peer == self_) {
      return false;
    }
    const auto role = p2p["role"].get<std::string>();
    if (role != "offerer" && role != "answerer") {
      return false;
    }
    assignment.role =
        role == "offerer" ? app::P2pRole::kOfferer : app::P2pRole::kAnswerer;
    assignment.video = data.value("p2p_video", false);
    if (assignment.video && !video_) {
      return false;
    }
    if (ticket_) {
      return assignment.session == assignment_.session &&
             assignment.peer == assignment_.peer &&
             assignment.role == assignment_.role &&
             assignment.video == assignment_.video;
    }
    ticket_ = session_.Begin(assignment, now);
    if (!ticket_) {
      return false;
    }
    assignment_ = std::move(assignment);
    logging::Emit(
        logging::Level::kInfo, "p2p.assignment",
        {{"generation", media_},
         {"state",
          assignment_.role == app::P2pRole::kOfferer ? "offerer" : "answerer"},
         {"ok", assignment_.video}});
    routes_ = Routes(members);
    routes_revision_ = 1;
    SendState("connecting");
    auto early = std::move(early_);
    early_.clear();
    early_sdp_ = 0;
    for (const auto& wire : early) {
      if (!Notification(wire.method, wire.data, now)) {
        return false;
      }
    }
    return error_ == app::ErrorCode::kNone;
  } catch (const Json::exception&) {
    return false;
  }
}
void P2pCoordinator::MembersChanged(const app::MembersSnapshot& members,
                                    Time now) {
  if (!ticket_ || error_ != app::ErrorCode::kNone) {
    return;
  }
  auto routes = Routes(members);
  const bool same = routes.size() == routes_.size() &&
                    std::equal(routes.begin(), routes.end(), routes_.begin(),
                               [](const auto& a, const auto& b) {
                                 return a.active == b.active;
                               });
  if (same) {
    return;
  }
  if (routes_revision_ == std::numeric_limits<std::uint64_t>::max()) {
    Fail(app::ErrorCode::kCapacity);
    return;
  }
  routes_ = std::move(routes);
  ++routes_revision_;
  if (selected_ && !route_deadline_) {
    route_deadline_ = now + timeout_;
    video_blank_ = false;
  }
}
bool P2pCoordinator::MatchedWire(const Json& data, bool from) const {
  return Text(data, "session", 64) && data["session"] == assignment_.session &&
         (!from ||
          (Text(data, "from", 64) && data["from"] == assignment_.peer));
}
bool P2pCoordinator::Notification(const std::string& method, const Json& data,
                                  Time now) {
  if (!armed_ || error_ != app::ErrorCode::kNone) {
    return true;
  }
  try {
    const bool close = method == "p2p.close";
    const bool sdp = method == "p2p.offer" || method == "p2p.answer";
    if (!close && !sdp && method != "p2p.candidate") {
      return false;
    }
    if (ticket_ && !MatchedWire(data, !close)) {
      return true;
    }  // Wrong peer/old session is ignored.
    if (!Text(data, "session", 64) || (!close && !Text(data, "from", 64))) {
      return false;
    }
    const auto candidate =
        method == "p2p.candidate" ? Candidate(data) : std::nullopt;
    if ((sdp && !Sdp(data)) || (method == "p2p.candidate" && !candidate)) {
      return false;
    }
    if (!ticket_) {
      if (early_.size() >= 102 || (sdp && early_sdp_ != 0)) {
        Fail(app::ErrorCode::kCapacity);
        return false;
      }
      early_.push_back({method, data});
      if (sdp) {
        ++early_sdp_;
      }
      return true;
    }
    if (session_.Tick(now)) {
      Fail(app::ErrorCode::kTimeout);
      return false;
    }
    if (close) {
      session_.Close(*ticket_);
      error_ = app::ErrorCode::kNetwork;
    } else if (sdp) {
      if (!session_.RemoteSdp(*ticket_, assignment_.peer, method == "p2p.offer",
                              data["sdp"].get_ref<const std::string&>())) {
        return false;
      }
      remote_sdp_ = data["sdp"].get<std::string>();
    } else if (!session_.RemoteCandidate(*ticket_, assignment_.peer,
                                         *candidate)) {
      Fail(session_.phase() == app::P2pPhase::kFailed
               ? app::ErrorCode::kCapacity
               : app::ErrorCode::kProtocol);
      return false;
    }
    return true;
  } catch (const Json::exception&) {
    return false;
  }
}
bool P2pCoordinator::Send(const std::string& method, Json data) {
  if (!ticket_ || !notify_) {
    return false;
  }
  data["session"] = assignment_.session;
  if (method != "p2p.state") {
    data["to"] = assignment_.peer;
  }
  if (!notify_(method, data)) {
    error_ = app::ErrorCode::kNetwork;
    return false;
  }
  return true;
}
void P2pCoordinator::SendState(const char* state) {
  Json data{{"state", state}};
  if (ice_path_ != media::PeerIcePath::kUnknown) {
    data["path"] = IcePath(ice_path_);
  }
  if (!Send("p2p.state", std::move(data)) && error_ == app::ErrorCode::kNone) {
    error_ = app::ErrorCode::kNetwork;
  }
}
void P2pCoordinator::Fail(app::ErrorCode error) {
  if (error_ != app::ErrorCode::kNone) {
    return;
  }
  error_ = error;
  if (ticket_) {
    session_.Fail(*ticket_);
    SendState("failed");
  }
}
bool P2pCoordinator::StartJob(std::optional<std::uint64_t> id,
                              media::ReceiveJobKind kind, std::uint64_t path,
                              Time now) {
  if (!id) {
    return false;
  }  // Bounded queue backpressure; retry without losing input.
  job_ = Job{*id, path, kind, *ticket_, now + timeout_, routes_revision_};
  return true;
}
void P2pCoordinator::Event(const media::PeerEvent& event, Time now) {
  if (event.kind == media::PeerEventKind::kCandidate) {
    if (!session_.LocalCandidate(*ticket_, event.candidate)) {
      Fail(app::ErrorCode::kCapacity);
      return;
    }
    Json data{{"candidate", event.candidate.candidate}};
    if (!event.candidate.mid.empty()) {
      data["sdp_mid"] = event.candidate.mid;
    }
    if (event.candidate.mline_index >= 0) {
      data["sdp_mline_index"] = event.candidate.mline_index;
    }
    if (!Send("p2p.candidate", std::move(data))) {
      Fail(app::ErrorCode::kNetwork);
    }
    return;
  }
  if (event.path != media::PeerIcePath::kUnknown) {
    ice_path_ = event.path;
  }
  if (event.kind == media::PeerEventKind::kTransport) {
    if (event.state == media::PeerTransportState::kFailed ||
        event.state == media::PeerTransportState::kClosed) {
      Fail(app::ErrorCode::kNetwork);
      return;
    }
    if (event.state == media::PeerTransportState::kDisconnected) {
      connected_ = false;
      if (session_.Disconnected(*ticket_, now)) {
        SendState("connecting");
      }
    } else if (event.state == media::PeerTransportState::kConnected) {
      connected_ = true;
    }
  }
  if (selected_ && connected_ && ice_path_ != media::PeerIcePath::kUnknown) {
    if (session_.Connected(*ticket_, ice_path_, now)) {
      SendState("connected");
    } else if (session_.phase() == app::P2pPhase::kFailed) {
      Fail(app::ErrorCode::kTimeout);
    }
  }
}
bool P2pCoordinator::Reply(const media::ReceiveReply& reply, Time now) {
  if (!job_ || reply.job != job_->id || reply.generation != media_ ||
      !ticket_ || !session_.Matches(job_->ticket) || reply.kind != job_->kind ||
      (job_->kind != media::ReceiveJobKind::kPreparePath &&
       reply.path != job_->path)) {
    return false;
  }
  const auto job = *job_;
  job_.reset();
  if (job.kind == media::ReceiveJobKind::kPreparePath && !reply.cancelled &&
      reply.error == media::ReceiveError::kNone && reply.path != 0 &&
      reply.path != initial_path_) {
    // Retain the allocated resource identity even if its completion is late.
    // The parent must be able to retire it when negotiation is cancelled.
    path_ = reply.path;
  }
  if (reply.cancelled) {
    Fail(app::ErrorCode::kCancelled);
    return true;
  }
  if (now >= job.deadline || session_.Tick(now)) {
    Fail(app::ErrorCode::kTimeout);
    return true;
  }
  if (reply.kind != job.kind ||
      (job.kind != media::ReceiveJobKind::kPreparePath &&
       reply.path != job.path)) {
    Fail(app::ErrorCode::kProtocol);
    return true;
  }
  if (job.kind == media::ReceiveJobKind::kPollPeerEvents &&
      reply.peer_events.overflow) {
    Fail(app::ErrorCode::kCapacity);
    return true;
  }
  if (reply.error != media::ReceiveError::kNone) {
    Fail(MediaError(reply.error));
    return true;
  }
  switch (job.kind) {
    case media::ReceiveJobKind::kPreparePath:
      if (reply.path == 0 || reply.path == initial_path_) {
        Fail(app::ErrorCode::kInternal);
      } else {
        path_ = reply.path;
      }
      break;
    case media::ReceiveJobKind::kCreatePeerOffer:
      if (!session_.LocalOfferReady(*ticket_, reply.sdp) ||
          !Send("p2p.offer", {{"sdp", reply.sdp}})) {
        Fail(app::ErrorCode::kProtocol);
      }
      break;
    case media::ReceiveJobKind::kAnswerPath:
      remote_ready_ = true;
      applied_routes_ = job.routes_revision;
      if (!media::ValidPeerSdp(reply.sdp) ||
          !session_.RemoteApplied(*ticket_) ||
          !Send("p2p.answer", {{"sdp", reply.sdp}})) {
        Fail(app::ErrorCode::kProtocol);
      }
      break;
    case media::ReceiveJobKind::kApplyPeerAnswer:
      remote_ready_ = true;
      applied_routes_ = job.routes_revision;
      if (!session_.RemoteApplied(*ticket_)) {
        Fail(app::ErrorCode::kProtocol);
      }
      break;
    case media::ReceiveJobKind::kUpdatePeerTracks:
      applied_routes_ = job.routes_revision;
      if (applied_routes_ == routes_revision_) {
        route_deadline_.reset();
        video_blank_ = false;
      }
      break;
    case media::ReceiveJobKind::kAddPeerCandidate:
      candidate_.reset();
      break;
    case media::ReceiveJobKind::kPollPeerEvents:
      if (reply.peer_events.overflow || reply.peer_events.events.size() > 128 ||
          !events_.empty()) {
        Fail(app::ErrorCode::kCapacity);
      } else {
        for (const auto& event : reply.peer_events.events) {
          events_.push_back(event);
        }
      }
      break;
    case media::ReceiveJobKind::kSelectPath:
      if (reply.active_path != path_ ||
          !session_.Connected(*ticket_, ice_path_, now)) {
        Fail(app::ErrorCode::kInternal);
      } else {
        selected_ = true;
        if (routes_revision_ != applied_routes_) {
          route_deadline_ = now + timeout_;
          video_blank_ = false;
        }
        SendState("connected");
      }
      break;
    case media::ReceiveJobKind::kRetirePath:
      if (reply.active_path != path_) {
        Fail(app::ErrorCode::kInternal);
      } else {
        initial_path_ = 0;
      }
      break;
    default:
      Fail(app::ErrorCode::kInternal);
      break;
  }
  return true;
}
void P2pCoordinator::Tick(Time now) {
  if (!armed_ || !ticket_ || error_ != app::ErrorCode::kNone) {
    return;
  }
  if (session_.Tick(now) || (job_ && now >= job_->deadline) ||
      (route_deadline_ && now >= *route_deadline_)) {
    Fail(app::ErrorCode::kTimeout);
    return;
  }
  for (int count = 0;
       count < 8 && !events_.empty() && error_ == app::ErrorCode::kNone;
       ++count) {
    auto event = std::move(events_.front());
    events_.pop_front();
    Event(event, now);
  }
  if (job_ || error_ != app::ErrorCode::kNone) {
    return;
  }
  using Kind = media::ReceiveJobKind;
  if (path_ == 0) {
    StartJob(worker_.PreparePath(media_, media::MediaPathKind::kP2p),
             Kind::kPreparePath, 0, now);
    return;
  }
  if (session_.phase() == app::P2pPhase::kMakingOffer) {
    StartJob(worker_.CreatePeerOffer(media_, path_, assignment_.video),
             Kind::kCreatePeerOffer, path_, now);
    return;
  }
  if (remote_sdp_) {
    const auto id =
        assignment_.role == app::P2pRole::kAnswerer
            ? worker_.AnswerPath(media_, path_, *remote_sdp_, routes_)
            : worker_.ApplyPeerAnswer(media_, path_, *remote_sdp_, routes_);
    if (StartJob(id,
                 assignment_.role == app::P2pRole::kAnswerer
                     ? Kind::kAnswerPath
                     : Kind::kApplyPeerAnswer,
                 path_, now)) {
      remote_sdp_.reset();
    }
    return;
  }
  if (remote_ready_ && routes_revision_ != applied_routes_) {
    if (!selected_ || video_blank_) {
      StartJob(worker_.UpdatePeerTracks(media_, path_, routes_),
               Kind::kUpdatePeerTracks, path_, now);
    }
    return;
  }
  if (!candidate_) {
    candidate_ = session_.TakeCandidate(*ticket_);
  }
  if (candidate_) {
    StartJob(worker_.AddPeerCandidate(media_, path_, *candidate_),
             Kind::kAddPeerCandidate, path_, now);
    return;
  }
  if (!managed_ && connected_ && !selected_ &&
      ice_path_ != media::PeerIcePath::kUnknown &&
      session_.phase() == app::P2pPhase::kConnecting) {
    StartJob(worker_.SelectPath(media_, path_), Kind::kSelectPath, path_, now);
    return;
  }
  if (!managed_ && selected_ && initial_path_ != 0) {
    StartJob(worker_.RetirePath(media_, initial_path_), Kind::kRetirePath,
             initial_path_, now);
    return;
  }
  if (events_.empty() && now >= next_events_) {
    if (StartJob(worker_.PollPeerEvents(media_, path_), Kind::kPollPeerEvents,
                 path_, now)) {
      next_events_ = now + std::chrono::milliseconds(50);
    }
  }
}
void P2pCoordinator::Stop() {
  if (armed_ && ticket_) {
    session_.Close(*ticket_);
    SendState("closed");
  }
  armed_ = selected_ = connected_ = false;
  ticket_.reset();
  job_.reset();
  early_.clear();
  events_.clear();
  candidate_.reset();
  remote_sdp_.reset();
  routes_.clear();
  early_sdp_ = 0;
  path_ = initial_path_ = 0;
  routes_revision_ = applied_routes_ = 0;
  remote_ready_ = video_blank_ = false;
  route_deadline_.reset();
  ice_path_ = media::PeerIcePath::kUnknown;
}
}  // namespace rtc_client::engine
