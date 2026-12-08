// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_session.h
 *  @brief One control-thread P2P negotiation; no SDK, JSON or transport.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_P2P_SESSION_H_
#define RTC_RK_CLIENT_APPLICATION_P2P_SESSION_H_
#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>
#include <set>
#include <string>
#include "rtc_client/media/peer_negotiation.h"
namespace rtc_client::application {
enum class P2pRole { kOfferer, kAnswerer };
enum class P2pPhase {
  kIdle,
  kMakingOffer,
  kAwaitOffer,
  kAwaitAnswer,
  kApplyingRemote,
  kConnecting,
  kConnected,
  kFailed,
  kClosed
};
struct P2pAssignment {
  std::uint64_t generation = 0;
  std::string session, peer;
  P2pRole role = P2pRole::kAnswerer;
  bool video = false;
};
struct P2pTicket {
  std::uint64_t generation = 0, serial = 0;
  std::string session;
};
/** Tickets guard SDK completions; wire input additionally authenticates peer.
 * Every negotiation has a 10s deadline and one total candidate budget (100).
 * A connection may assign at most 64 unique sessions; reconnect resets history.
 */
class P2pSession final {
 public:
  using Time = std::chrono::steady_clock::time_point;
  std::optional<P2pTicket> Begin(P2pAssignment assignment, Time now);
  bool Matches(const P2pTicket& ticket) const;
  bool LocalOfferReady(const P2pTicket& ticket, const std::string& sdp);
  bool RemoteSdp(const P2pTicket& ticket, const std::string& from, bool offer,
                 const std::string& sdp);
  bool RemoteApplied(const P2pTicket& ticket);
  bool RemoteCandidate(const P2pTicket& ticket, const std::string& from,
                       media::PeerCandidate candidate);
  bool LocalCandidate(const P2pTicket& ticket,
                      const media::PeerCandidate& candidate);
  std::optional<media::PeerCandidate> TakeCandidate(const P2pTicket& ticket);
  bool Connected(const P2pTicket& ticket, media::PeerIcePath path, Time now);
  bool Disconnected(const P2pTicket& ticket, Time now);
  bool Fail(const P2pTicket& ticket);
  bool Close(const P2pTicket& ticket);
  bool Tick(Time now);
  P2pPhase phase() const { return phase_; }
  media::PeerIcePath path() const { return path_; }

 private:
  bool Live(const P2pTicket& ticket) const;
  bool ChargeCandidate();
  P2pAssignment assignment_;
  P2pTicket ticket_;
  std::set<std::string> seen_;
  std::deque<media::PeerCandidate> candidates_;
  std::size_t candidate_count_ = 0;
  P2pPhase phase_ = P2pPhase::kIdle;
  media::PeerIcePath path_ = media::PeerIcePath::kUnknown;
  Time deadline_{};
  bool remote_applied_ = false;
};
}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_P2P_SESSION_H_
