// Copyright (c) 2026 rtc-rk-win contributors.
/** @file talk_session_port.cpp
 *  @brief Real talk.v1 session handshake, heartbeat, room and graceful exit.
 */

#include "talk_session_port.h"
#include "remote_tracks.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>

#include <asio/post.hpp>

#include "rtc_client/application/session_contracts.h"
#include "rtc_client/logging/logger.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/media/receiver.h"
#include "rtc_client/protocol/message.h"
#include "rtc_client/signaling/rpc.h"
#include "rtc_client/signaling/transport.h"

namespace rtc_client::engine {
namespace app = application;
using Clock = std::chrono::steady_clock;
using Json = protocol::Json;
namespace {
app::ErrorCode RpcError(int code) {
  switch (code) {
    case 401:
      return app::ErrorCode::kUnauthorized;
    case 403:
      return app::ErrorCode::kForbidden;
    case 487:
      return app::ErrorCode::kCancelled;
    case 504:
      return app::ErrorCode::kTimeout;
    case 480:
      return app::ErrorCode::kNetwork;
    default:
      return app::ErrorCode::kProtocol;
  }
}

app::ErrorCode TransportFailure(TransportClose close) {
  switch (close.error) {
    case TransportError::kUnauthorized:
      return app::ErrorCode::kUnauthorized;
    case TransportError::kForbidden:
      return app::ErrorCode::kForbidden;
    case TransportError::kTls:
      return app::ErrorCode::kTls;
    case TransportError::kTimeout:
      return app::ErrorCode::kTimeout;
    case TransportError::kProtocol:
      return app::ErrorCode::kProtocol;
    case TransportError::kConfiguration:
      return app::ErrorCode::kConfiguration;
    default:
      return app::ErrorCode::kNetwork;
  }
}

Json Capabilities(bool receive_audio, bool receive_video, bool p2p) {
  return {{"client",
           {{"platform", "linux-arm64"},
            {"version", "0.1.0"},
            {"sdk", receive_audio ? "audio-receive" : "session-control"}}},
          {"caps",
           {{"audio",
             {{"codecs", receive_audio ? Json::array({"opus"}) : Json::array()},
              {"aec", "none"}}},
            {"video",
             {{"codecs", receive_video
                             ? Json::array({{{"name", "h264"}, {"hw", false}}})
                             : Json::array()},
              {"max_recv", receive_video ? 2 : 0}}},
            {"receive_only", true},
            {"p2p", receive_audio && p2p},
            {"p2p_video", receive_video && p2p},
            {"sfu_sdp", "unified-plan"}}}};
}
}  // namespace

TalkSessionPort::TalkSessionPort(
    asio::io_context& io, SessionEngineOptions options,
    std::shared_ptr<const app::TokenProvider> credentials,
    std::shared_ptr<MicrophoneGate> gate, Done done, Fault fault,
    media::ReceiverFactory receiver_factory)
    : io_(io),
      options_(std::move(options)),
      credentials_(std::move(credentials)),
      gate_(std::move(gate)),
      done_(std::move(done)),
      fault_(std::move(fault)),
      transport_(io),
      rpc_([this](const std::string& text) { return transport_.Send(text); }),
      receiver_(options_.audio_receive
                    ? media::ReceiveWorker::Create(std::move(receiver_factory))
                    : nullptr),
      p2p_(receiver_ ? std::make_unique<P2pCoordinator>(
                           *receiver_,
                           [this](const std::string& method, const Json& data) {
                             return transport_.is_open() &&
                                    transport_.Send(
                                        protocol::Notification(method, data));
                           })
                     : nullptr) {
  if (receiver_ && options_.automatic_media &&
      options_.media_preference != app::MediaPreference::kP2p) {
    auto_ = std::make_unique<AutoCoordinator>(
        *receiver_,
        [this](const std::string& method, const Json& data) {
          return transport_.is_open() &&
                 transport_.Send(protocol::Notification(method, data));
        },
        [this](const ServerRequest& request, const RpcResult& result) {
          return rpc_.Respond(request, result, Clock::now());
        });
  }
  rpc_.SetHandlers(
      [this](const ServerRequest& request) { OnOffer(request); },
      [this](const protocol::Message& message) { OnNotification(message); });
}

bool TalkSessionPort::valid() const {
  return !options_.audio_receive || receiver_ != nullptr;
}
media::ReceiveStatus TalkSessionPort::audio_status() const {
  auto status = audio_status_;
  status.backend.video.requested_revision = video_requested_;
  status.backend.video.completed_revision = video_completed_;
  status.backend.video.scene_error = video_scene_error_;
  if ((offer_ || (p2p_ && p2p_->video_invalidated()) ||
       (auto_ && auto_->invalidated())) &&
      status.backend.video.enabled) {
    // Request opaque GUI before removing any current display lease. The GUI
    // returns an empty scene only after restoring its placeholder.
    status.backend.video.selected.reset();
    status.backend.video.tracks.clear();
    status.backend.video.scene_revision = 0;
    status.backend.video.renderer.views = {};
  }
  status.enabled = receiver_ != nullptr;
  status.resources_closed = !receiver_ || receiver_->closed();
  return status;
}

bool TalkSessionPort::SetVideoScene(RenderScene scene) {
  if (!receiver_ || !media_ready_ || leaving_ || closing_ || !ready_ ||
      !audio_status_.backend.video.enabled || video_scene_job_ ||
      (offer_ && (!awaiting_video_blank_ || !scene.views.empty())) ||
      (auto_ && auto_->invalidated() &&
       (!auto_->needs_blank() || !scene.views.empty())) ||
      (p2p_ && p2p_->video_invalidated() &&
       (!p2p_->needs_video_blank() || !scene.views.empty())) ||
      scene.generation != media_generation_ ||
      scene.revision <= video_requested_) {
    return false;
  }
  const auto revision = scene.revision;
  const bool empty = scene.views.empty();
  video_scene_job_ = receiver_->SetVideoScene(std::move(scene));
  if (!video_scene_job_) {
    return false;
  }
  video_requested_ = revision;
  video_scene_empty_ = empty;
  video_poll_.Accept(revision, empty, Clock::now());
  return true;
}

bool TalkSessionPort::Start(const app::SessionAction& action) {
  if (pending_) {
    return false;
  }
  pending_ = action;
  try {
    if (const auto* connect = std::get_if<app::Connect>(&action.payload)) {
      return Open(*connect);
    }
    if (std::holds_alternative<app::CloseTransport>(action.payload)) {
      CloseMedia();
      if (receiver_ && !receiver_->closed()) {
        waiting_media_close_ = true;
      } else {
        Close();
      }
      return true;
    }
    if (!ready_ || !transport_.is_open()) {
      Finish(app::ErrorCode::kNetwork);
      return true;
    }
    if (const auto* join = std::get_if<app::JoinRoom>(&action.payload)) {
      members_.Begin(self_uid_, join->display);
    }
    if (std::holds_alternative<app::JoinRoom>(action.payload) && receiver_) {
      if (media_generation_ == std::numeric_limits<std::uint64_t>::max()) {
        Finish(app::ErrorCode::kInternal);
        return true;
      }
      // Prepare one media context before any SFU/P2P signaling can arrive.
      ++media_generation_;
      if (p2p_ && options_.media_preference == app::MediaPreference::kP2p) {
        p2p_->Arm(connection_generation_, media_generation_, self_uid_,
                  options_.video_receive.has_value(),
                  options_.control.action_timeout);
      }
      if (auto_) {
        auto_->Arm(connection_generation_, media_generation_, self_uid_,
                   options_.video_receive.has_value(),
                   options_.control.action_timeout, options_.media_preference);
      }
      initialize_job_ = receiver_->Initialize(
          media_generation_, {*options_.audio_receive, ice_servers_,
                              options_.video_receive, media_generation_});
      audio_status_ = {};
      consecutive_inspect_timeouts_ = 0;
      audio_status_.generation = media_generation_;
      if (!initialize_job_) {
        Finish(app::ErrorCode::kPortRejected);
      }
      return true;
    }
    if (const auto* gain = std::get_if<app::SetOutputGain>(&action.payload)) {
      if (!receiver_ || !media_ready_) {
        Finish(app::ErrorCode::kInvalidState);
        return true;
      }
      gain_job_ = receiver_->SetOutputGain(media_generation_, gain->gain);
      if (!gain_job_) {
        Finish(app::ErrorCode::kCapacity);
      }
      return true;
    }
    if (!std::holds_alternative<app::JoinRoom>(action.payload)) {
      leaving_ = true;
      CloseMedia();
      if (receiver_ && !receiver_->closed()) {
        waiting_media_close_ = true;
        return true;
      }
    }
    return ContinueAction();
  } catch (...) {
    // Third-party JSON/provider boundary; no credentials in error text.
    Finish(app::ErrorCode::kInternal);
    return true;
  }
}

bool TalkSessionPort::ContinueAction() {
  if (std::holds_alternative<app::CloseTransport>(pending_->payload)) {
    Close();
    return true;
  }
  if (const auto* join = std::get_if<app::JoinRoom>(&pending_->payload)) {
    leaving_ = false;
    Json data{{"room_id", join->room_id},
              {"display", join->display},
              {"media",
               {{"audio", {{"send", false}, {"muted", true}}},
                {"video", {{"send", false}}}}}};
    if (options_.media_preference != app::MediaPreference::kAuto) {
      data["policy"] = {{"media_mode", std::string(app::MediaPreferenceName(
                                           options_.media_preference))}};
    }
    return Request("room.join", data);
  }
  if (const auto* leave =
          std::get_if<app::LeaveSessionRoom>(&pending_->payload)) {
    leaving_ = true;
    return Request("room.leave", {{"room_id", leave->room_id}});
  }
  StopTimers();
  return Request("session.bye", Json::object());
}

void TalkSessionPort::OnOffer(const ServerRequest& request) {
  if (auto_ &&
      (request.method == "sfu.offer" || request.method == "room.mediaMode")) {
    if (!media_ready_ || leaving_ || closing_ || !ready_) {
      rpc_.Respond(request, {false, 487, Json::object()}, Clock::now());
    } else {
      auto_->Request(request, members_.snapshot(), Clock::now());
    }
    return;
  }
  int code = 501;
  if (options_.media_preference == app::MediaPreference::kP2p) {
    if (leaving_ || closing_ || !ready_ || !media_ready_) {
      rpc_.Respond(request, {false, 487, Json::object()}, Clock::now());
      return;
    }
    if (request.method == "sfu.offer") {
      rpc_.Respond(request, {false, 488, Json::object()}, Clock::now());
      return;  // A solo strict participant may wait, but never starts SFU.
    }
    if (request.method == "room.mediaMode") {
      const auto mode = request.data.find("mode");
      if (mode != request.data.end() && mode->is_string() && *mode == "p2p" &&
          p2p_ &&
          p2p_->Begin(request.data, members_.snapshot(), Clock::now())) {
        media_mode_ = app::MediaMode::kP2p;
        rpc_.Respond(request, {true, 0, Json::object()}, Clock::now());
      } else {
        rpc_.Respond(request, {false, 409, Json::object()}, Clock::now());
        Fail(mode != request.data.end() && *mode == "sfu"
                 ? app::ErrorCode::kMediaModeConflict
                 : app::ErrorCode::kProtocol);
      }
      return;
    }
  }
  if (request.method == "sfu.offer") {
    code = 488;
    if (receiver_ && media_ready_ && !leaving_ && !closing_ && ready_) {
      code = 400;
      auto tracks = ParseRemoteTracks(request.data);
      const auto sdp = request.data.find("sdp");
      if (tracks && sdp != request.data.end() && sdp->is_string()) {
        if (offer_) {
          code = 486;
        } else {
          offer_ = request;
          offer_deadline_ = Clock::now() + options_.control.action_timeout;
          awaiting_video_blank_ =
              options_.video_receive &&
              std::any_of(audio_status_.backend.video.renderer.views.begin(),
                          audio_status_.backend.video.renderer.views.end(),
                          [](const auto& view) { return view.id != 0; });
          TryAnswerOffer();
          return;
        }
      }
    }
  }
  rpc_.Respond(request, {false, code, Json::object()}, Clock::now());
}

void TalkSessionPort::TryAnswerOffer() {
  if (!offer_ || answer_job_ || awaiting_video_blank_ || !media_ready_) {
    return;
  }
  auto tracks = ParseRemoteTracks(offer_->data);
  if (!tracks) {
    Fail(app::ErrorCode::kProtocol);
    return;
  }
  answer_job_ = receiver_->Answer(media_generation_,
                                  offer_->data.at("sdp").get<std::string>(),
                                  std::move(*tracks));
}

void TalkSessionPort::CloseMedia() noexcept {
  if (auto_) {
    try {
      auto_->Stop();
    } catch (...) {
      close_error_ = app::ErrorCode::kInternal;
    }
  }
  if (p2p_) {
    try {
      p2p_->Stop();
    } catch (...) {
      close_error_ = app::ErrorCode::kInternal;
    }
  }
  members_.Clear();
  media_mode_ = app::MediaMode::kUnknown;
  media_ready_ = false;
  levels_requested_ = false;
  initialize_job_.reset();
  answer_job_.reset();
  inspect_job_.reset();
  video_poll_.Reset();
  gain_job_.reset();
  video_scene_job_.reset();
  video_scene_empty_ = true;
  awaiting_video_blank_ = false;
  offer_deadline_.reset();
  video_requested_ = video_completed_ = 0;
  video_scene_error_ = 0;
  inspect_deadline_.reset();
  if (offer_ && transport_.is_open()) {
    try {
      // Unblock the SFU immediately; the local destruction barrier stays
      // active.
      rpc_.Respond(*offer_, {false, 487, Json::object()}, Clock::now());
    } catch (...) {
      // Cancellation is noexcept; dependency/allocation failure is observable.
      if (close_error_ == app::ErrorCode::kNone) {
        close_error_ = app::ErrorCode::kInternal;
      }
    }
  }
  offer_.reset();
  if (receiver_) {
    receiver_->Close();
  }
}

void TalkSessionPort::PollMedia() {
  members_.ExpireLevels();
  if (!receiver_) {
    return;
  }
  if (offer_deadline_ && Clock::now() >= *offer_deadline_) {
    Fail(app::ErrorCode::kTimeout);
    return;
  }
  TryAnswerOffer();
  if (inspect_deadline_ && Clock::now() >= *inspect_deadline_) {
    // The control loop must not wait forever for an SDK owner-thread job.
    audio_status_.backend.error = media::ReceiveError::kTimeout;
    Fail(app::ErrorCode::kTimeout);
  }
  for (auto& reply : receiver_->TakeReplies()) {
    if (auto_ && auto_->Reply(reply, Clock::now())) {
      continue;
    }
    if (p2p_ && p2p_->Reply(reply, Clock::now())) {
      if (!reply.cancelled && reply.error == media::ReceiveError::kNone &&
          reply.kind == media::ReceiveJobKind::kUpdatePeerTracks) {
        audio_status_.backend.video = std::move(reply.snapshot.video);
      }
      continue;
    }
    if (reply.cancelled || reply.generation != media_generation_) {
      continue;
    }
    if (video_scene_job_ && reply.job == *video_scene_job_) {
      video_scene_job_.reset();
      logging::Emit(reply.error == media::ReceiveError::kNone
                        ? logging::Level::kInfo
                        : logging::Level::kError,
                    "video.scene_ack",
                    {{"sequence", reply.scene_revision},
                     {"code", static_cast<int>(reply.error)},
                     {"ok", video_scene_empty_},
                     {"operation", auto_ ? auto_->phase() : 0}});
      video_completed_ = reply.scene_revision;
      video_scene_error_ = static_cast<std::uint32_t>(reply.error);
      audio_status_.backend.video = std::move(reply.snapshot.video);
      if (auto_ && auto_->needs_blank() && video_scene_empty_) {
        if (reply.error == media::ReceiveError::kNone) {
          auto_->Blanked();
        } else {
          Fail(app::ErrorCode::kInternal);
        }
      }
      if (p2p_ && p2p_->needs_video_blank() && video_scene_empty_) {
        if (reply.error != media::ReceiveError::kNone) {
          Fail(app::ErrorCode::kInternal);
        } else {
          p2p_->VideoBlanked();
        }
      }
      if (awaiting_video_blank_) {
        if (reply.error != media::ReceiveError::kNone) {
          Fail(app::ErrorCode::kInternal);
        } else {
          awaiting_video_blank_ = false;
          TryAnswerOffer();
        }
      }
      continue;
    }
    if (gain_job_ && reply.job == *gain_job_) {
      gain_job_.reset();
      if (reply.error != media::ReceiveError::kNone &&
          reply.error != media::ReceiveError::kInvalidArgument) {
        audio_status_.backend.error = reply.error;
      }
      if (pending_ &&
          std::holds_alternative<app::SetOutputGain>(pending_->payload)) {
        Finish(reply.error == media::ReceiveError::kNone
                   ? app::ErrorCode::kNone
                   : reply.error == media::ReceiveError::kInvalidArgument
                         ? app::ErrorCode::kInvalidArgument
                         : reply.error == media::ReceiveError::kTimeout
                               ? app::ErrorCode::kTimeout
                               : app::ErrorCode::kInternal);
      }
      continue;
    }
    if (inspect_job_ && reply.job == *inspect_job_) {
      inspect_job_.reset();
      inspect_deadline_.reset();
      if (reply.kind == media::ReceiveJobKind::kVideoSnapshot) {
        if (reply.cancelled || reply.error != media::ReceiveError::kNone) {
          Fail(app::ErrorCode::kInternal);
          continue;
        }
        if ((!auto_ || !auto_->invalidated()) &&
            (!p2p_ || !p2p_->video_invalidated())) {
          audio_status_.backend.video = reply.snapshot.video;
          video_poll_.Observe(reply.snapshot.video);
        }
        continue;  // Video metadata must not overwrite audio/ICE health.
      }
      audio_status_.backend = reply.snapshot;
      if (reply.error == media::ReceiveError::kTimeout) {
        if (++consecutive_inspect_timeouts_ >= 3) {
          Fail(app::ErrorCode::kTimeout);
        }
      } else if (reply.error != media::ReceiveError::kNone) {
        Fail(app::ErrorCode::kInternal);
      } else {
        consecutive_inspect_timeouts_ = 0;
      }
      continue;
    }
    if (initialize_job_ && reply.job == *initialize_job_) {
      initialize_job_.reset();
      if (reply.error != media::ReceiveError::kNone) {
        audio_status_.backend.error = reply.error;
        Fail(app::ErrorCode::kInternal);
      } else if (pending_ &&
                 std::holds_alternative<app::JoinRoom>(pending_->payload)) {
        media_ready_ = true;
        if (p2p_) {
          p2p_->SetInitialPath(reply.active_path);
        }
        if (auto_) {
          auto_->InitialPath(reply.active_path);
        }
        ContinueAction();
      }
    } else if (answer_job_ && reply.job == *answer_job_) {
      answer_job_.reset();
      if (offer_ && transport_.is_open() && media_ready_) {
        const auto request = std::move(*offer_);
        offer_.reset();
        offer_deadline_.reset();
        audio_status_.backend.video = std::move(reply.snapshot.video);
        if (reply.error == media::ReceiveError::kNone && !reply.sdp.empty()) {
          ++audio_status_.answers;
          if (!rpc_.Respond(request, {true, 0, {{"sdp", reply.sdp}}},
                            Clock::now())) {
            Fail(app::ErrorCode::kProtocol);
          }
        } else {
          // Empty SDP is a failed backend result even without an error code.
          audio_status_.backend.error =
              reply.error == media::ReceiveError::kNone
                  ? media::ReceiveError::kSdp
                  : reply.error;
          rpc_.Respond(request, {false, 488, Json::object()}, Clock::now());
          Fail(app::ErrorCode::kProtocol);
        }
      }
    }
  }
  if (auto_ && media_ready_ && !leaving_ && !closing_) {
    if (auto_->needs_blank() && !video_scene_job_ &&
        (video_requested_ == 0 ||
         (video_scene_empty_ && video_completed_ == video_requested_ &&
          video_scene_error_ == 0))) {
      auto_->Blanked();
    }
    auto_->Tick(Clock::now());
    if (auto snapshot = auto_->TakeSnapshot()) {
      audio_status_.backend = std::move(*snapshot);
    }
    if (auto_->error() != app::ErrorCode::kNone) {
      Fail(auto_->error());
      return;
    }
    if (auto_->refresh_requested()) {
      const auto revision = auto_->RefreshStarted();
      const auto generation = media_generation_;
      const auto id = rpc_.Begin(
          "sfu.restartIce", {{"pc", "recv"}},
          [this, generation, revision](RpcResult result) {
            if (auto_ && generation == media_generation_ && media_ready_) {
              auto_->RefreshResult(
                  revision, result.ok,
                  result.ok && result.data.value("empty", false));
            }
          },
          Clock::now(), std::chrono::seconds(4));
      if (id.empty()) {
        auto_->RefreshResult(revision, false, false);
      }
    }
  }
  if (!auto_ && p2p_ && media_ready_ && !leaving_ && !closing_) {
    // An acknowledged empty scene already proves there is no GUI aperture.
    // An in-flight nonempty scene must finish, then GUI must blank it first.
    if (p2p_->needs_video_blank() && !video_scene_job_ &&
        (video_requested_ == 0 ||
         (video_scene_empty_ && video_completed_ == video_requested_ &&
          video_scene_error_ == 0))) {
      p2p_->VideoBlanked();
    }
    p2p_->Tick(Clock::now());
    if (p2p_->error() != app::ErrorCode::kNone) {
      Fail(p2p_->error());
      return;
    }
  }
  if (receiver_->closed() && deferred_close_) {
    const auto error = *deferred_close_;
    deferred_close_.reset();
    waiting_media_close_ = false;
    Finish(error);
  } else if (receiver_->closed() && waiting_media_close_) {
    waiting_media_close_ = false;
    if (pending_) {
      ContinueAction();
    }
  }
  if (receiver_->closed()) {
    const auto error = audio_status_.backend.error;
    audio_status_.backend = {};
    audio_status_.backend.error = error;
  } else if (media_ready_ && (!p2p_ || !p2p_->assigned() || p2p_->selected()) &&
             !inspect_job_ && !answer_job_ &&
             (!p2p_ || !p2p_->video_invalidated()) &&
             (!auto_ || !auto_->invalidated())) {
    const auto now = Clock::now();
    if (now >= next_inspect_) {
      inspect_job_ = receiver_->Inspect(media_generation_);
      next_inspect_ = now + std::chrono::seconds(1);
    } else if (video_poll_.due(now)) {
      inspect_job_ = receiver_->InspectVideo(media_generation_);
      video_poll_.Attempted(now);
    }
    if (inspect_job_) {
      inspect_deadline_ = now + options_.control.action_timeout;
    }
  }
}

bool TalkSessionPort::Open(const app::Connect& connect) {
  if (transport_active_ || connect.endpoint != options_.endpoint ||
      connection_serial_ == std::numeric_limits<std::uint64_t>::max()) {
    Finish(app::ErrorCode::kConfiguration);
    return true;
  }
  auto token = credentials_->CachedToken(options_.endpoint);
  if (!token || token->empty()) {
    Finish(app::ErrorCode::kUnauthorized);
    return true;
  }
  if (!ResetRpc()) {
    Finish(app::ErrorCode::kInternal);
    return true;
  }
  const std::uint64_t serial = ++connection_serial_;
  connection_generation_ = pending_->ticket.generation;
  ready_ = hello_sent_ = bye_complete_ = leaving_ = closing_ = false;
  failure_ = close_error_ = app::ErrorCode::kNone;
  TransportOptions settings;
  settings.url = options_.endpoint;
  settings.ca_file = options_.ca_file;
  settings.development_allow_ws = options_.development_allow_ws;
  settings.connect_timeout = options_.control.action_timeout;
  transport_active_ = true;
  const bool accepted =
      transport_.Connect(std::move(settings), std::move(*token),
                         {[this, serial] {
                            if (serial == connection_serial_ && !closing_) {
                              Hello();
                            }
                          },
                          [this, serial](std::string text) {
                            if (serial == connection_serial_) {
                              OnMessage(text);
                            }
                          },
                          [this, serial](TransportClose close) {
                            if (serial == connection_serial_) {
                              OnClosed(close);
                            }
                          }});
  if (!accepted) {
    transport_active_ = false;
    Finish(app::ErrorCode::kConfiguration);
  }
  return true;
}

bool TalkSessionPort::Request(const std::string& method, const Json& data) {
  const app::ActionTicket ticket = pending_->ticket;
  const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
      pending_->deadline - Clock::now());
  if (remaining.count() <= 0) {
    Finish(app::ErrorCode::kTimeout);
    return true;
  }
  const std::string id = rpc_.Begin(
      method, data,
      [this, ticket](RpcResult result) {
        if (!IsPending(ticket)) {
          return;
        }
        if (!result.ok) {
          Finish(RpcError(result.code));
        } else if (!ValidateResponse(result)) {
          logging::Emit(logging::Level::kError, "join.invalid",
                        {{"code", static_cast<int>(validation_error_)}});
          Finish(validation_error_);
        } else {
          Finish(app::ErrorCode::kNone);
        }
      },
      Clock::now(), remaining);
  if (id.empty() && IsPending(ticket)) {
    Finish(app::ErrorCode::kPortRejected);
  }
  return true;
}

void TalkSessionPort::Hello() {
  if (!pending_ || !std::holds_alternative<app::Connect>(pending_->payload)) {
    return;
  }
  hello_sent_ = true;
  const bool p2p_capable =
      receiver_ != nullptr &&
      (options_.media_preference == app::MediaPreference::kP2p ||
       (options_.media_preference == app::MediaPreference::kAuto && auto_));
  logging::Emit(
      logging::Level::kInfo, "hello.capability",
      {{"ok", p2p_capable},
       {"count", receiver_ != nullptr},
       {"code", options_.video_receive.has_value()},
       {"state",
        std::string(app::MediaPreferenceName(options_.media_preference))}});
  Request("session.hello",
          Capabilities(receiver_ != nullptr, options_.video_receive.has_value(),
                       p2p_capable));
}

bool TalkSessionPort::ValidateHello(const Json& data) {
  for (const char* key : {"session_id", "uid"}) {
    const auto field = data.find(key);
    if (field == data.end() || !field->is_string() || field->empty() ||
        field->get_ref<const std::string&>().size() > 256) {
      return false;
    }
  }
  const auto interval = data.find("heartbeat_interval");
  if (interval != data.end() && !interval->is_number_integer()) {
    return false;
  }
  heartbeat_seconds_ = data.value("heartbeat_interval", 15);
  if (heartbeat_seconds_ < 1 || heartbeat_seconds_ > 30 ||
      data.value("resumed", false)) {
    return false;  // No resume request/capability has been implemented yet.
  }
  ice_servers_.clear();
  if (receiver_) {
    const auto servers = data.find("ice_servers");
    if (servers != data.end()) {
      if (!servers->is_array() || servers->size() > 16) {
        return false;
      }
      for (const auto& server : *servers) {
        if (!server.is_object() || !server.contains("urls")) {
          return false;
        }
        media::IceServer ice;
        if (server["urls"].is_string()) {
          ice.urls.push_back(server["urls"].get<std::string>());
        } else if (server["urls"].is_array() && server["urls"].size() <= 8) {
          for (const auto& url : server["urls"]) {
            if (!url.is_string()) {
              return false;
            }
            ice.urls.push_back(url.get<std::string>());
          }
        } else {
          return false;
        }
        ice.username = server.value("username", std::string{});
        ice.credential = server.value("credential", std::string{});
        ice_servers_.push_back(std::move(ice));
      }
    }
    if (!media::ValidReceiverOptions({*options_.audio_receive, ice_servers_})) {
      return false;
    }
  }
  ready_ = heartbeat_enabled_ = true;
  self_uid_ = data.at("uid").get<std::string>();
  next_ping_ = Clock::now() + std::chrono::seconds(heartbeat_seconds_);
  return true;
}

bool TalkSessionPort::ValidateResponse(const RpcResult& result) {
  validation_error_ = app::ErrorCode::kProtocol;
  try {
    if (std::holds_alternative<app::Connect>(pending_->payload)) {
      return ValidateHello(result.data);
    }
    if (const auto* join = std::get_if<app::JoinRoom>(&pending_->payload)) {
      logging::Emit(logging::Level::kInfo, "join.mode",
                    {{"state", result.data.value("media_mode", std::string{})},
                     {"ok", result.data.contains("p2p")},
                     {"count", result.data.contains("peers") &&
                                       result.data["peers"].is_array()
                                   ? result.data["peers"].size()
                                   : 0},
                     {"code", result.data.value("p2p_video", false)}});
      const auto room = result.data.find("room");
      if (room != result.data.end() && room->is_object() &&
          room->contains("policy") && (*room)["policy"].is_object()) {
        const auto& policy = (*room)["policy"];
        logging::Emit(logging::Level::kInfo, "join.policy",
                      {{"state", policy.value("media_mode", std::string{})},
                       {"reason", policy.value("talk_mode", std::string{})}});
      }
      const auto mode = result.data.find("media_mode");
      if (mode == result.data.end() || !mode->is_string() ||
          room == result.data.end() || !room->is_object() ||
          room->value("room_id", std::string{}) != join->room_id ||
          !result.data.contains("peers") || !result.data["peers"].is_array()) {
        return false;
      }
      if ((options_.media_preference == app::MediaPreference::kSfu ||
           (!auto_ &&
            options_.media_preference != app::MediaPreference::kP2p)) &&
          *mode != "sfu") {
        return false;
      }
      const bool accepted =
          (!room->contains("role") ||
           members_.Updated({{"uid", self_uid_}, {"role", (*room)["role"]}})) &&
          members_.Context(*room, result.data.value("floor", Json::object())) &&
          members_.Complete(result.data.at("peers"));
      if (!accepted) {
        return false;
      }
      if (auto_) {
        return auto_->Joined(result.data, members_.snapshot(), Clock::now());
      }
      if (options_.media_preference == app::MediaPreference::kP2p) {
        if (*mode == "sfu" && result.data["peers"].empty()) {
          media_mode_ = app::MediaMode::kUnknown;  // Waiting, not SFU media.
        } else if (*mode == "p2p" && p2p_ &&
                   p2p_->Begin(result.data, members_.snapshot(),
                               Clock::now())) {
          media_mode_ = app::MediaMode::kP2p;
        } else {
          if (*mode == "sfu") {
            validation_error_ = app::ErrorCode::kMediaModeConflict;
          } else if (p2p_ && p2p_->error() != app::ErrorCode::kNone) {
            validation_error_ = p2p_->error();
          }
          return false;
        }
      } else {
        media_mode_ = app::MediaMode::kSfu;
      }
      return accepted;
    }
    if (std::holds_alternative<app::SendBye>(pending_->payload)) {
      bye_complete_ = true;
    }
    return true;
  } catch (const Json::exception&) {
    return false;
  }
}

void TalkSessionPort::OnMessage(const std::string& text) {
  const auto message = protocol::Decode(text);
  if (!message) {
    Fail(app::ErrorCode::kProtocol);
    return;
  }
  rpc_.Receive(*message, Clock::now());
}

void TalkSessionPort::OnNotification(const protocol::Message& message) {
  if (message.method.rfind("p2p.", 0) == 0) {
    if (auto_ && media_ready_ && !leaving_ && !closing_) {
      if (!auto_->Notification(message.method, message.data, Clock::now())) {
        Fail(app::ErrorCode::kProtocol);
      }
      return;
    }
    if (p2p_ && options_.media_preference == app::MediaPreference::kP2p &&
        media_ready_ && !leaving_ && !closing_) {
      if (!p2p_->Notification(message.method, message.data, Clock::now())) {
        Fail(p2p_->error() == app::ErrorCode::kNone ? app::ErrorCode::kProtocol
                                                    : p2p_->error());
      }
    }
    return;
  }
  if ((message.method == "room.peerJoined" && !members_.Joined(message.data)) ||
      (message.method == "room.peerLeft" && !members_.Left(message.data)) ||
      (message.method == "room.peerUpdated" &&
       !members_.Updated(message.data)) ||
      (message.method == "room.audioLevels" &&
       !members_.Levels(message.data)) ||
      (message.method == "floor.state" && !members_.Floor(message.data)) ||
      (message.method == "room.policyChanged" &&
       !members_.Context({{"policy", message.data}}, Json::object()))) {
    Fail(app::ErrorCode::kProtocol);
    return;
  }
  if (auto_ && media_ready_ && !leaving_ && !closing_ &&
      (message.method == "room.peerJoined" ||
       message.method == "room.peerLeft" ||
       message.method == "room.peerUpdated")) {
    auto_->MembersChanged(members_.snapshot(), Clock::now());
  }
  if (p2p_ && media_ready_ && !leaving_ && !closing_ &&
      (message.method == "room.peerJoined" ||
       message.method == "room.peerLeft" ||
       message.method == "room.peerUpdated")) {
    p2p_->MembersChanged(members_.snapshot(), Clock::now());
  }
  if (message.method == "media.forceMute" ||
      message.method == "floor.revoked" ||
      message.method == "room.policyChanged") {
    gate_->Close();
  }
  if (message.method == "session.kicked") {
    Fail(app::ErrorCode::kUnauthorized);
  } else if (message.method == "room.closed") {
    const auto reason = message.data.find("reason");
    if (leaving_ && reason != message.data.end() && *reason == "empty") {
      return;
    }
    Fail(app::ErrorCode::kProtocol);
  }
}

void TalkSessionPort::Finish(app::ErrorCode error) {
  if (!pending_) {
    return;
  }
  const auto ticket = pending_->ticket;
  pending_.reset();
  asio::post(io_, [done = done_, ticket, error] { done(ticket, error); });
}

bool TalkSessionPort::IsPending(app::ActionTicket ticket) const {
  return pending_ && pending_->ticket == ticket;
}

bool TalkSessionPort::ResetRpc() {
  if (rpc_generation_ == std::numeric_limits<std::uint64_t>::max()) {
    return false;
  }
  rpc_.Reset(++rpc_generation_);
  return true;
}

void TalkSessionPort::Cancel(app::ActionTicket ticket) noexcept {
  if (!IsPending(ticket)) {
    return;
  }
  pending_.reset();
  waiting_media_close_ = false;
  deferred_close_.reset();
  CloseMedia();
  StopTimers();
  // No old RPC callback may complete the new leave/bye transaction.
  try {
    ResetRpc();
  } catch (...) {
    gate_->Close();
  }
}

void TalkSessionPort::StopTimers() {
  heartbeat_enabled_ = ping_pending_ = false;
  next_ping_.reset();
}

void TalkSessionPort::Tick(app::ControlTime now) {
  PollMedia();
  rpc_.Tick(now);
  if (ready_ && members_.ready() && !leaving_ && !closing_ &&
      !levels_requested_) {
    levels_requested_ = true;
    rpc_.Begin(
        "room.subscribeLevels", {{"enabled", true}}, [](RpcResult) {}, now,
        std::chrono::seconds(5));
  }
  if (!ready_ || !heartbeat_enabled_ || !next_ping_ || ping_pending_ ||
      now < *next_ping_) {
    return;
  }
  ping_pending_ = true;
  const auto serial = connection_serial_;
  const auto id = rpc_.Begin(
      "session.ping", Json::object(),
      [this, serial](RpcResult result) {
        if (serial != connection_serial_ || !heartbeat_enabled_) {
          return;
        }
        ping_pending_ = false;
        if (!result.ok) {
          Fail(RpcError(result.code));
        } else {
          next_ping_ = Clock::now() + std::chrono::seconds(heartbeat_seconds_);
        }
      },
      now, std::chrono::seconds(5));
  if (id.empty()) {
    Fail(app::ErrorCode::kPortRejected);
  }
}

void TalkSessionPort::Fail(app::ErrorCode error) {
  logging::Emit(logging::Level::kError, "session.failed",
                {{"code", static_cast<int>(error)}});
  CloseMedia();
  gate_->Close();
  StopTimers();
  ready_ = false;
  if (failure_ == app::ErrorCode::kNone) {
    failure_ = error;
  }
  if (pending_ &&
      !std::holds_alternative<app::CloseTransport>(pending_->payload)) {
    Finish(error);
  }
  transport_.Close();
}

void TalkSessionPort::Close() {
  closing_ = true;
  StopTimers();
  ResetRpc();
  if (!transport_active_) {
    Finish(app::ErrorCode::kNone);
    return;
  }
  if (hello_sent_ && !bye_complete_ && transport_.is_open()) {
    const auto ticket = pending_->ticket;
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(
            pending_->deadline - Clock::now());
    if (remaining.count() > 0) {
      const auto id = rpc_.Begin(
          "session.bye", Json::object(),
          [this, ticket](RpcResult result) {
            if (IsPending(ticket)) {
              bye_complete_ = result.ok;
              if (!result.ok) {
                close_error_ = RpcError(result.code);
              }
              transport_.Close();
            }
          },
          Clock::now(), std::min(remaining, std::chrono::milliseconds(1000)));
      if (!id.empty()) {
        return;
      }
      close_error_ = app::ErrorCode::kPortRejected;
    }
  }
  transport_.Close();
}

void TalkSessionPort::OnClosed(TransportClose close) {
  CloseMedia();
  transport_active_ = ready_ = false;
  StopTimers();
  const bool expected = pending_ && std::holds_alternative<app::CloseTransport>(
                                        pending_->payload);
  const auto error =
      failure_ != app::ErrorCode::kNone ? failure_ : TransportFailure(close);
  if (pending_) {
    const bool clean_close =
        close.error == TransportError::kClosed &&
        (close.close_code == 1000 || close.close_code == 1001);
    const auto completion =
        expected ? (clean_close ? close_error_ : error) : error;
    if (expected && receiver_ && !receiver_->closed()) {
      deferred_close_ = completion;
    } else {
      Finish(completion);
    }
  } else {
    const auto generation = connection_generation_;
    asio::post(
        io_, [fault = fault_, generation, error] { fault(generation, error); });
  }
  rpc_.Close();
}

}  // namespace rtc_client::engine
