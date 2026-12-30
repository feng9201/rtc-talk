// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_coordinator.h
 *  @brief Control-thread room negotiation; no SDK or GUI dependencies.
 */
#ifndef RTC_RK_CLIENT_ENGINE_P2P_COORDINATOR_H_
#define RTC_RK_CLIENT_ENGINE_P2P_COORDINATOR_H_
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "rtc_client/application/members.h"
#include "rtc_client/application/p2p_session.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/protocol/message.h"
namespace rtc_client::engine {
class P2pCoordinator final {
 public:
  using Time = application::ControlTime;
  using Notify = std::function<bool(const std::string&, const protocol::Json&)>;
  P2pCoordinator(media::ReceiveWorker& worker, Notify notify);
  void Arm(std::uint64_t connection, std::uint64_t media, std::string self,
           bool video, std::chrono::milliseconds timeout, bool managed = false);
  void SetInitialPath(std::uint64_t path) { initial_path_ = path; }
  bool Begin(const protocol::Json& data,
             const application::MembersSnapshot& members, Time now);
  bool Notification(const std::string& method, const protocol::Json& data,
                    Time now);
  bool Reply(const media::ReceiveReply& reply, Time now);
  void MembersChanged(const application::MembersSnapshot& members, Time now);
  bool video_invalidated() const {
    return selected_ && routes_revision_ != applied_routes_;
  }
  bool needs_video_blank() const {
    return video_invalidated() && !video_blank_;
  }
  void VideoBlanked() {
    if (needs_video_blank()) {
      video_blank_ = true;
    }
  }
  void Tick(Time now);
  void Stop();
  bool assigned() const { return ticket_.has_value(); }
  bool selected() const { return selected_; }
  std::uint64_t path() const { return path_; }
  bool Ready() const;
  bool Selected(Time now);
  bool MatchesSession(const protocol::Json& data) const;
  void ResumePolling(Time now) {
    if (job_ && job_->kind == media::ReceiveJobKind::kPollPeerEvents)
      job_->deadline = now + timeout_;
  }
  bool busy() const { return job_.has_value(); }
  application::ErrorCode error() const { return error_; }

 private:
  struct Wire {
    std::string method;
    protocol::Json data;
  };
  struct Job {
    std::uint64_t id, path;
    media::ReceiveJobKind kind;
    application::P2pTicket ticket;
    Time deadline;
    std::uint64_t routes_revision;
  };
  bool StartJob(std::optional<std::uint64_t> id, media::ReceiveJobKind kind,
                std::uint64_t path, Time now);
  bool Send(const std::string& method, protocol::Json data);
  void SendState(const char* state);
  void Fail(application::ErrorCode error);
  void Event(const media::PeerEvent& event, Time now);
  bool MatchedWire(const protocol::Json& data, bool from) const;
  std::vector<media::RemoteTrack> Routes(
      const application::MembersSnapshot& members) const;
  media::ReceiveWorker& worker_;
  const Notify notify_;
  application::P2pSession session_;
  std::optional<application::P2pTicket> ticket_;
  application::P2pAssignment assignment_;
  std::optional<Job> job_;
  std::deque<Wire> early_;
  std::deque<media::PeerEvent> events_;
  std::optional<media::PeerCandidate> candidate_;
  std::optional<std::string> remote_sdp_;
  std::vector<media::RemoteTrack> routes_;
  std::string self_;
  std::uint64_t connection_ = 0, media_ = 0, path_ = 0, initial_path_ = 0;
  std::chrono::milliseconds timeout_{8000};
  Time next_events_{};
  std::optional<Time> route_deadline_;
  std::uint64_t routes_revision_ = 0, applied_routes_ = 0;
  bool remote_ready_ = false, video_blank_ = false, managed_ = false;
  media::PeerIcePath ice_path_ = media::PeerIcePath::kUnknown;
  application::ErrorCode error_ = application::ErrorCode::kNone;
  std::size_t early_sdp_ = 0;
  bool armed_ = false, video_ = false, connected_ = false, selected_ = false;
};
}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_P2P_COORDINATOR_H_
