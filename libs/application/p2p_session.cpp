// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_session.cpp
 *  @brief Role sequencing, stale completion rejection and early ICE buffering.
 */
#include "rtc_client/application/p2p_session.h"
#include <algorithm>
#include <limits>
#include <utility>
namespace rtc_client::application {
namespace {
bool Identity(const std::string& value) {
  return !value.empty() && value.size() <= 64 &&
         std::none_of(value.begin(), value.end(), [](unsigned char byte) {
           return byte < 0x20 || byte == 0x7f;
         });
}
}  // namespace
std::optional<P2pTicket> P2pSession::Begin(P2pAssignment assignment, Time now) {
  if (assignment.generation == 0 ||
      assignment.generation < ticket_.generation ||
      !Identity(assignment.session) || !Identity(assignment.peer) ||
      (assignment.role != P2pRole::kOfferer &&
       assignment.role != P2pRole::kAnswerer) ||
      ticket_.serial == std::numeric_limits<std::uint64_t>::max()) {
    return std::nullopt;
  }
  if (assignment.generation == ticket_.generation &&
      (seen_.count(assignment.session) != 0 || seen_.size() >= 64)) {
    return std::nullopt;
  }
  if (assignment.generation != ticket_.generation) {
    seen_.clear();
  }
  seen_.insert(assignment.session);
  P2pTicket ticket{assignment.generation, ticket_.serial + 1,
                   assignment.session};
  assignment_ = std::move(assignment);
  ticket_ = ticket;
  candidates_.clear();
  candidate_count_ = 0;
  remote_applied_ = false;
  path_ = media::PeerIcePath::kUnknown;
  phase_ = assignment_.role == P2pRole::kOfferer ? P2pPhase::kMakingOffer
                                                 : P2pPhase::kAwaitOffer;
  deadline_ = now + std::chrono::seconds(10);
  return ticket;
}
bool P2pSession::Matches(const P2pTicket& ticket) const {
  return ticket.generation != 0 && ticket.generation == ticket_.generation &&
         ticket.serial == ticket_.serial && ticket.session == ticket_.session;
}
bool P2pSession::Live(const P2pTicket& ticket) const {
  return Matches(ticket) && phase_ != P2pPhase::kIdle &&
         phase_ != P2pPhase::kFailed && phase_ != P2pPhase::kClosed;
}
bool P2pSession::LocalOfferReady(const P2pTicket& ticket,
                                 const std::string& sdp) {
  if (!Live(ticket) || phase_ != P2pPhase::kMakingOffer ||
      !media::ValidPeerSdp(sdp)) {
    return false;
  }
  phase_ = P2pPhase::kAwaitAnswer;
  return true;
}
bool P2pSession::RemoteSdp(const P2pTicket& ticket, const std::string& from,
                           bool offer, const std::string& sdp) {
  if (!Live(ticket) || from != assignment_.peer || !media::ValidPeerSdp(sdp)) {
    return false;
  }
  if (offer ? phase_ != P2pPhase::kAwaitOffer
            : phase_ != P2pPhase::kAwaitAnswer) {
    return false;
  }
  phase_ = P2pPhase::kApplyingRemote;
  return true;
}
bool P2pSession::RemoteApplied(const P2pTicket& ticket) {
  if (!Live(ticket) || phase_ != P2pPhase::kApplyingRemote) {
    return false;
  }
  remote_applied_ = true;
  phase_ = P2pPhase::kConnecting;
  return true;
}
bool P2pSession::ChargeCandidate() {
  if (candidate_count_ >= media::kMaxPeerCandidates) {
    phase_ = P2pPhase::kFailed;
    candidates_.clear();
    return false;
  }
  ++candidate_count_;
  return true;
}
bool P2pSession::RemoteCandidate(const P2pTicket& ticket,
                                 const std::string& from,
                                 media::PeerCandidate candidate) {
  if (!Live(ticket) || from != assignment_.peer ||
      !media::ValidPeerCandidate(candidate)) {
    return false;
  }
  if (!ChargeCandidate()) {
    return false;
  }
  candidates_.push_back(std::move(candidate));
  return true;
}
bool P2pSession::LocalCandidate(const P2pTicket& ticket,
                                const media::PeerCandidate& candidate) {
  return Live(ticket) && media::ValidPeerCandidate(candidate) &&
         ChargeCandidate();
}
std::optional<media::PeerCandidate> P2pSession::TakeCandidate(
    const P2pTicket& ticket) {
  if (!Live(ticket) || !remote_applied_ || candidates_.empty()) {
    return std::nullopt;
  }
  auto value = std::move(candidates_.front());
  candidates_.pop_front();
  return value;
}
bool P2pSession::Connected(const P2pTicket& ticket, media::PeerIcePath path,
                           Time now) {
  if (!Live(ticket) ||
      (phase_ != P2pPhase::kConnecting && phase_ != P2pPhase::kConnected) ||
      (path != media::PeerIcePath::kHost &&
       path != media::PeerIcePath::kSrflx &&
       path != media::PeerIcePath::kRelay)) {
    return false;
  }
  if (phase_ == P2pPhase::kConnecting && now >= deadline_) {
    Fail(ticket);
    return false;
  }
  if (phase_ == P2pPhase::kConnected && path_ == path) {
    return false;
  }
  phase_ = P2pPhase::kConnected;
  path_ = path;
  return true;
}
bool P2pSession::Disconnected(const P2pTicket& ticket, Time now) {
  if (!Live(ticket) || phase_ != P2pPhase::kConnected) {
    return false;
  }
  phase_ = P2pPhase::kConnecting;
  deadline_ = now + std::chrono::seconds(10);
  return true;
}
bool P2pSession::Fail(const P2pTicket& ticket) {
  if (!Live(ticket)) {
    return false;
  }
  phase_ = P2pPhase::kFailed;
  candidates_.clear();
  return true;
}
bool P2pSession::Close(const P2pTicket& ticket) {
  if (!Matches(ticket)) {
    return false;
  }
  phase_ = P2pPhase::kClosed;
  candidates_.clear();
  return true;
}
bool P2pSession::Tick(Time now) {
  if (phase_ == P2pPhase::kIdle || phase_ == P2pPhase::kConnected ||
      phase_ == P2pPhase::kFailed || phase_ == P2pPhase::kClosed ||
      now < deadline_) {
    return false;
  }
  return Fail(ticket_);
}
}  // namespace rtc_client::application
