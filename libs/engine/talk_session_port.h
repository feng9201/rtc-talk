// Copyright (c) 2026 rtc-rk-win contributors.
/** @file talk_session_port.h
 *  @brief Private, control-thread-confined talk.v1 WS/RPC session adapter.
 */
#ifndef RTC_RK_CLIENT_ENGINE_TALK_SESSION_PORT_H_
#define RTC_RK_CLIENT_ENGINE_TALK_SESSION_PORT_H_

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <asio/io_context.hpp>

#include "auto_coordinator.h"
#include "member_registry.h"
#include "p2p_coordinator.h"
#include "video_scene_poll.h"
#include "rtc_client/application/credentials.h"
#include "rtc_client/application/members.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/engine/session_engine.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/media/receiver.h"
#include "rtc_client/protocol/message.h"
#include "rtc_client/signaling/rpc.h"
#include "rtc_client/signaling/transport.h"

namespace rtc_client::engine {

/** Internal adapter; Engine keeps it alive until its IO runner is joined. */
class TalkSessionPort final : public application::SessionPort {
 public:
  using Done =
      std::function<void(application::ActionTicket, application::ErrorCode)>;
  using Fault = std::function<void(std::uint64_t, application::ErrorCode)>;
  TalkSessionPort(asio::io_context& io, SessionEngineOptions options,
                  std::shared_ptr<const application::TokenProvider> credentials,
                  std::shared_ptr<MicrophoneGate> gate, Done done, Fault fault,
                  media::ReceiverFactory receiver_factory);
  bool valid() const;
  std::optional<application::ControlTime> recovery_deadline() const {
    return recovery_deadline_;
  }
  application::MediaMode media_mode() const {
    return auto_ ? auto_->actual() : media_mode_;
  }
  media::ReceiveStatus audio_status() const;
  application::MediaModeSnapshot transition() const {
    application::MediaModeSnapshot result;
    if (auto_) {
      result.automatic_supported = true;
      result.transition_revision = auto_->revision();
      result.target = auto_->target();
      result.phase = auto_->phase();
      result.switch_error = static_cast<std::uint32_t>(auto_->last_error());
    }
    return result;
  }
  application::MembersSnapshot members() const { return members_.snapshot(); }
  bool SetVideoScene(RenderScene scene);
  bool Start(const application::SessionAction& action) override;
  void Cancel(application::ActionTicket ticket) noexcept override;
  void Tick(application::ControlTime now);
  void StopTimers();

 private:
  bool Open(const application::Connect& connect);
  bool Request(const std::string& method, const protocol::Json& data);
  void Close();
  void Hello();
  void OnMessage(const std::string& text);
  void OnClosed(TransportClose close);
  void OnNotification(const protocol::Message& message);
  bool ValidateResponse(const RpcResult& result);
  bool ValidateHello(const protocol::Json& data);
  void Finish(application::ErrorCode error);
  void Fail(application::ErrorCode error);
  bool IsPending(application::ActionTicket ticket) const;
  bool ResetRpc();
  bool ContinueAction();
  void OnOffer(const ServerRequest& request);
  void TryAnswerOffer();
  void CloseMedia() noexcept;
  void CheckMediaHealth(const media::ReceiveSnapshot& snapshot);
  void RestartReceiveIce();
  bool RestoreRoom(const application::JoinRoom& join);
  std::string session_id_, target_room_, target_display_;
  std::optional<protocol::Json> resumed_room_;
  std::optional<double> applied_gain_;
  bool join_sent_ = false, preserve_session_ = false;
  bool confirmed_ = false, detached_ = false, retained_ = false;
  std::optional<application::ControlTime> disconnected_since_, ice_deadline_;
  std::uint64_t ice_attempt_ = 0;
  void PollMedia();

  asio::io_context& io_;
  const SessionEngineOptions options_;
  const std::shared_ptr<const application::TokenProvider> credentials_;
  const std::shared_ptr<MicrophoneGate> gate_;
  const Done done_;
  const Fault fault_;
  WsTransport transport_;
  RpcPeer rpc_;
  MemberRegistry members_;
  application::MediaMode media_mode_ = application::MediaMode::kUnknown;
  std::string self_uid_;
  std::unique_ptr<media::ReceiveWorker> receiver_;
  std::unique_ptr<P2pCoordinator> p2p_;
  std::unique_ptr<AutoCoordinator> auto_;
  std::vector<media::IceServer> ice_servers_;
  std::optional<ServerRequest> offer_;
  std::optional<application::ControlTime> offer_deadline_;
  bool awaiting_video_blank_ = false;
  std::optional<std::uint64_t> initialize_job_;
  std::optional<std::uint64_t> answer_job_;
  std::optional<std::uint64_t> inspect_job_;
  std::optional<std::uint64_t> gain_job_;
  std::optional<std::uint64_t> video_scene_job_;
  std::uint64_t video_requested_ = 0, video_completed_ = 0;
  std::uint32_t video_scene_error_ = 0;
  bool video_scene_empty_ = true;
  std::optional<application::ControlTime> inspect_deadline_;
  int consecutive_inspect_timeouts_ = 0;
  media::ReceiveStatus audio_status_;
  application::ControlTime next_inspect_{};
  VideoScenePoll video_poll_;
  std::uint64_t media_generation_ = 0;
  bool media_ready_ = false;
  bool levels_requested_ = false;
  bool waiting_media_close_ = false;
  bool waiting_fresh_join_ = false;
  std::optional<application::ErrorCode> deferred_close_;
  std::optional<application::SessionAction> pending_;
  std::optional<application::ControlTime> next_ping_;
  std::uint64_t connection_serial_ = 0;
  std::uint64_t connection_generation_ = 0;
  std::uint64_t rpc_generation_ = 1;
  std::optional<application::ControlTime> media_close_started_;
  bool media_close_slow_ = false;
  unsigned missed_pings_ = 0;
  application::ControlTime hello_sent_at_{};
  std::optional<std::chrono::seconds> resume_ttl_;
  std::optional<application::ControlTime> recovery_deadline_;
  int heartbeat_seconds_ = 15;
  bool transport_active_ = false;
  bool ready_ = false;
  bool hello_sent_ = false;
  bool bye_complete_ = false;
  bool leaving_ = false;
  bool closing_ = false;
  bool heartbeat_enabled_ = false;
  bool ping_pending_ = false;
  application::ErrorCode validation_error_ = application::ErrorCode::kProtocol;
  application::ErrorCode failure_ = application::ErrorCode::kNone;
  application::ErrorCode close_error_ = application::ErrorCode::kNone;
};

}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_TALK_SESSION_PORT_H_
