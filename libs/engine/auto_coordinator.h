// Copyright (c) 2026 rtc-rk-win contributors.
/** @file auto_coordinator.h
 *  @brief Windows-compatible auto mode transactions on the control executor.
 */
#ifndef RTC_RK_CLIENT_ENGINE_AUTO_COORDINATOR_H_
#define RTC_RK_CLIENT_ENGINE_AUTO_COORDINATOR_H_
#include <chrono>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>
#include "p2p_coordinator.h"
#include "rtc_client/application/media_mode.h"
#include "rtc_client/signaling/rpc.h"
namespace rtc_client::engine {
class AutoCoordinator final {
 public:
  using Time = application::ControlTime;
  using Respond = std::function<bool(const ServerRequest&, const RpcResult&)>;
  AutoCoordinator(media::ReceiveWorker& worker, P2pCoordinator::Notify notify,
                  Respond respond);
  void Arm(std::uint64_t connection, std::uint64_t generation, std::string self,
           bool video, std::chrono::milliseconds timeout,
           application::MediaPreference preference =
               application::MediaPreference::kAuto);
  void InitialPath(std::uint64_t path);
  bool Joined(const protocol::Json& data,
              const application::MembersSnapshot& members, Time now);
  void Request(const ServerRequest& request,
               const application::MembersSnapshot& members, Time now);
  bool Notification(const std::string& method, const protocol::Json& data,
                    Time now);
  void MembersChanged(const application::MembersSnapshot& members, Time now);
  bool Reply(const media::ReceiveReply& reply, Time now);
  void Tick(Time now);
  void Stop();
  bool MatchesPeer(const protocol::Json& view) const {
    return view.contains("p2p") && p2p_.MatchesSession(view.at("p2p"));
  }
  bool CanRetain() const {
    return step_ == Step::kStable && !job_ && !offer_ && !mode_request_ &&
           !deferred_p2p_ && !deferred_sfu_ && !p2p_.video_invalidated() &&
           fatal_ == application::ErrorCode::kNone;
  }
  bool invalidated() const;
  bool needs_blank() const;
  void Blanked();
  bool refresh_requested() const {
    return refresh_requested_ && !refresh_sent_;
  }
  std::uint64_t RefreshStarted() {
    refresh_sent_ = true;
    return revision_;
  }
  void RefreshResult(std::uint64_t revision, bool ok, bool empty);
  application::MediaMode actual() const { return actual_; }
  application::ErrorCode error() const { return fatal_; }
  std::uint32_t phase() const { return static_cast<std::uint32_t>(step_); }
  std::uint64_t revision() const { return revision_; }
  application::MediaMode target() const { return target_mode_; }
  application::ErrorCode last_error() const { return last_error_; }
  std::optional<media::ReceiveSnapshot> TakeSnapshot();

 private:
  enum class Step {
    kStable,
    kBlank,
    kSuspend,
    kPrepare,
    kNegotiate,
    kInspect,
    kSelect,
    kRetire,
    kResume,
    kRollback
  };
  struct Job {
    std::uint64_t id, path;
    media::ReceiveJobKind kind;
    Time deadline;
  };
  bool Start(std::optional<std::uint64_t> id, media::ReceiveJobKind kind,
             std::uint64_t path, Time now);
  bool BeginP2p(const protocol::Json& data,
                const application::MembersSnapshot& members, Time now);
  void Begin(application::MediaMode target, Time now);
  void Abort(application::ErrorCode error);
  void Finish();
  void ArmPeer();
  void CancelDeferredPeer();
  void CommitSources(Time now);
  std::vector<media::RemoteTrack> VisibleTracks(
      std::vector<media::RemoteTrack> tracks) const;
  void Ack(const ServerRequest& request, bool ok, int code = 0,
           protocol::Json data = protocol::Json::object());
  media::ReceiveWorker& worker_;
  P2pCoordinator p2p_;
  Respond respond_;
  std::optional<ServerRequest> mode_request_, offer_;
  std::optional<Job> job_;
  std::optional<Time> source_admission_deadline_;
  std::optional<media::ReceiveSnapshot> snapshot_;
  application::MembersSnapshot members_;
  std::vector<media::RemoteTrack> sfu_tracks_, job_tracks_;
  bool sources_dirty_ = false;
  application::MediaPreference preference_ =
      application::MediaPreference::kAuto;
  application::MediaMode actual_ = application::MediaMode::kUnknown;
  application::MediaMode target_mode_ = application::MediaMode::kUnknown;
  application::ErrorCode fatal_ = application::ErrorCode::kNone;
  application::ErrorCode last_error_ = application::ErrorCode::kNone;
  Step step_ = Step::kStable;
  Time deadline_{}, next_inspect_{}, refresh_grace_{};
  std::chrono::milliseconds timeout_{5000};
  std::uint64_t connection_ = 0, generation_ = 0, revision_ = 0;
  std::uint64_t active_ = 0, sfu_ = 0, target_path_ = 0, old_ = 0;
  std::string self_;
  bool armed_ = false, video_ = false, blank_ = false, rolling_back_ = false;
  bool deferred_sfu_ = false, deferred_p2p_ = false;
  bool refresh_requested_ = false, refresh_sent_ = false, empty_ = false;
};
}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_AUTO_COORDINATOR_H_
