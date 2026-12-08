#include "rtcwin/engine/session_controller.h"
#include "Version.h"

#include "engine_log.h"
#include "rtcwin/engine/reconnect_controller.h"
#include "rtcwin/signaling/protocol.h"

#include <algorithm>
#include <chrono>
#include <mutex>
#include <utility>

namespace rtcwin::engine {
namespace {

using signaling::Json;

int ResponseCode(const Json& result) {
  return result.value("error", Json::object()).value("code", 500);
}

std::string ResponseMessage(const Json& result) {
  return result.value("error", Json::object())
      .value("msg", std::string("信令请求失败"));
}

bool HasP2pAllocation(const Json& data) {
  const Json allocation = data.value("p2p", Json::object());
  if (!allocation.is_object()) return false;
  const Json session = allocation.value("session", Json());
  const Json peer = allocation.value("peer", Json());
  return session.is_string() && !session.get_ref<const std::string&>().empty() &&
         peer.is_string() && !peer.get_ref<const std::string&>().empty();
}

std::vector<webrtc_media::IceServer> ParseIceServers(const Json& value) {
  std::vector<webrtc_media::IceServer> result;
  if (!value.is_array()) return result;
  for (const auto& item : value) {
    if (!item.is_object()) continue;
    webrtc_media::IceServer server;
    if (item.contains("urls")) {
      const Json& urls = item["urls"];
      if (urls.is_string()) {
        server.urls.push_back(urls.get<std::string>());
      } else if (urls.is_array()) {
        for (const auto& url : urls) {
          if (url.is_string()) server.urls.push_back(url.get<std::string>());
        }
      }
    }
    if (server.urls.empty() && item.contains("url") &&
        item["url"].is_string()) {
      server.urls.push_back(item["url"].get<std::string>());
    }
    server.username = item.value("username", std::string());
    server.password = item.value("credential",
                                 item.value("password", std::string()));
    if (!server.urls.empty()) result.push_back(std::move(server));
  }
  return result;
}

}  // namespace

struct SessionController::Impl {
  explicit Impl(Context context)
      : context(std::move(context)),
        heartbeat_timer(context.signaling.context()),
        reconnect_timer(context.signaling.context()) {}

  void ConnectAndJoin(const EngineCommand& command) {
    if (!command.data.is_object()) {
      EmitResponse(command.id, command.method, false, 400,
                   "连接参数不是有效 JSON");
      return;
    }
    const Json& request = command.data;
    const std::string url = request.value("url", std::string());
    const std::string token = request.value("token", std::string());
    const std::string uid = request.value("user_id", std::string());
    const std::string room_id = request.value("room_id", std::string());
    const std::string display = request.value("display", uid);
    const std::string media_mode =
        request.value("media_mode", std::string("auto"));
    const std::string talk_mode =
        request.value("talk_mode", std::string("free"));
    LOG_INFO(
        "join request uid={} room={} backend={} source={} mode={} talk={}",
        uid, room_id, request.value("audio_backend", std::string()),
        request.value("audio_source", std::string()), media_mode, talk_mode);
    const bool websocket_url =
        url.rfind("ws://", 0) == 0 || url.rfind("wss://", 0) == 0;
    if (!websocket_url || token.empty() || uid.empty() ||
        room_id.empty()) {
      EmitResponse(command.id, command.method, false, 400,
                   "信令地址、Token、用户标识和房间 ID 不能为空");
      return;
    }
    if (media_mode != "auto" && media_mode != "sfu" &&
        media_mode != "p2p") {
      EmitResponse(command.id, command.method, false, 400, "媒体模式无效");
      return;
    }
    if (talk_mode != "free" && talk_mode != "ptt" &&
        talk_mode != "moderated") {
      EmitResponse(command.id, command.method, false, 400, "发言模式无效");
      return;
    }

    webrtc_media::MediaConfig media_config;
    media_config.audio_backend =
        request.value("audio_backend", std::string("wasapi"));
    media_config.audio_source =
        request.value("audio_source", std::string("mic"));
    media_config.recording_device =
        request.value("recording_device", std::string());
    media_config.playout_device =
        request.value("playout_device", std::string());
    const std::string camera_device =
        request.value("camera_device", std::string());
    if (!camera_device.empty()) {
      try {
        media_config.camera_device_index = std::stoi(camera_device);
      } catch (const std::exception&) {
        EmitResponse(command.id, command.method, false, 400,
                     "摄像头设备编号无效");
        return;
      }
    }
    media_config.system_audio_device =
        request.value("system_audio_device", std::string());
    media_config.volume = std::clamp(request.value("volume", 60), 0, 100);
    media_config.muted = true;
    media_config.camera_width = request.value("camera_width", 1280);
    media_config.camera_height = request.value("camera_height", 720);
    media_config.screen_native_resolution = request.value("screen_native_resolution", false);
    if (media_config.camera_width < 16 || media_config.camera_height < 16 ||
        media_config.camera_width > 16384 || media_config.camera_height > 16384 ||
        media_config.camera_width % 2 || media_config.camera_height % 2) {
      EmitResponse(command.id, command.method, false, 400, "摄像头分辨率无效");
      return;
    }
    const bool audio_requested = media_config.audio_backend != "none";

    {
      std::lock_guard<std::mutex> lock(mutex);
      room = room_id;
      display_name = display;
      talk = talk_mode;
      session_id_.clear();
      has_joined_ = false;
      reconnect_controller_.Reset();
    }
    const std::uint64_t generation =
        context.session.BeginConnect(command.id, media_mode == "p2p");
    context.media.Configure(media_config, uid);
    context.media.Reset();
    Notify("session.state",
           Json{{"state", "connecting"}, {"generation", generation}});

    const auto fail_session = [this, generation](int code,
                                                 const std::string& message) {
      if (!context.session.IsCurrent(generation)) return;
      const std::uint64_t id = context.session.TakeJoinCommand(generation);
      context.session.MarkFailed(generation);
      if (id != 0) {
        EmitResponse(id, "session.connectAndJoin", false, code, message);
      }
      context.signaling.Post([this] { heartbeat_timer.cancel(); });
      context.post_to_worker([this, generation] {
        if (context.session.IsGeneration(generation)) context.media.Reset();
      });
    };

    const auto reject_forced_p2p = [this, generation, room_id, fail_session] {
      if (!context.session.IsCurrent(generation)) return;
      const std::string message =
          "强制 P2P 模式与服务端返回的房间模式或分配不一致，已退出房间";
      LOG_WARN("forced p2p rejected room={} generation={}", room_id, generation);
      context.signaling.Request(
          "room.leave", Json{{"room_id", room_id}},
          [this, generation](Json) {
            if (context.session.IsGeneration(generation) &&
                !context.session.IsCurrent(generation)) {
              context.signaling.Dispose();
            }
          });
      const bool joined = has_joined_;
      fail_session(409, message);
      if (joined) {
        Notify("session.closed",
               Json{{"reason", "forced_p2p"}, {"message", message}});
      }
    };

    connection_attempt_ = [this, generation, url, token, uid, room_id, display,
                           media_mode, talk_mode, audio_requested,
                           fail_session, reject_forced_p2p] {
    signaling::SignalingClient::Handlers handlers;
    handlers.on_open = [this, generation, uid, room_id, display, media_mode,
                        talk_mode, audio_requested, fail_session, reject_forced_p2p] {
      if (!context.session.IsCurrent(generation)) return;
      Json hello = {
          {"client",
           {{"platform", "windows-x64"},
            {"version", RTC_TALK_WIN_VERSION},
            {"sdk", "rtcwin-s4"}}},
          {"caps",
           {{"audio", {{"codecs", Json::array({"opus"})}, {"aec", "webrtc"}}},
            {"p2p", true},
            {"p2p_video", true},
            {"video",
             {{"codecs",
               Json::array({{{"name", "h264"}, {"hw", false}}})}}},
            {"sfu_sdp", "unified-plan"}}}};
      if (!session_id_.empty() &&
          context.session.snapshot().phase == SessionPhase::Reconnecting) {
        hello["resume"] = Json{{"session_id", session_id_}};
      }
      context.signaling.Request(
          "session.hello", hello,
          [this, generation, uid, room_id, display, media_mode, talk_mode,
           audio_requested, fail_session, reject_forced_p2p](Json result) {
            if (!context.session.IsCurrent(generation)) return;
            if (!result.value("ok", false)) {
              if (context.session.snapshot().phase ==
                  SessionPhase::Reconnecting) {
                ScheduleReconnect(generation);
              } else {
                fail_session(ResponseCode(result), ResponseMessage(result));
              }
              return;
            }
            const Json hello_data = result.value("data", Json::object());
            session_id_ = hello_data.value("session_id", session_id_);
            LOG_INFO(
                "session hello ok session={} resumed={} ice_servers={} heartbeat={}",
                hello_data.value("session_id", std::string()),
                hello_data.value("resumed", false),
                hello_data.value("ice_servers", Json::array()).size(),
                hello_data.value("heartbeat_interval", 15));
            context.media.SetIceServers(ParseIceServers(
                hello_data.value("ice_servers", Json::array())));
            const bool resumed = hello_data.value("resumed", false);
            if (resumed) {
              const Json resumed_room = hello_data.value("room", Json::object());
              if (media_mode == "p2p" &&
                  resumed_room.value("media_mode", std::string()) != "p2p") {
                reject_forced_p2p();
                return;
              }
              reconnect_controller_.Reset();
              if (!context.session.MarkSignalingReady(generation) ||
                  !context.session.MarkResumed(generation)) {
                return;
              }
              ScheduleHeartbeat(
                  hello_data.value("heartbeat_interval", 15), generation);
              Notify("session.resumed", hello_data);
              context.signaling.Request(
                  "room.subscribeLevels", Json{{"enabled", true}},
                  [this, generation](Json level_result) {
                    if (!context.session.IsCurrent(generation)) return;
                    if (!level_result.value("ok", false)) {
                      LOG_WARN("room.subscribeLevels failed code={} message={}",
                               ResponseCode(level_result),
                               ResponseMessage(level_result));
                    }
                  });
              return;
            }
            reconnect_controller_.Reset();
            if (!context.session.MarkSignalingReady(generation)) return;
            ScheduleHeartbeat(
                hello_data.value("heartbeat_interval", 15), generation);
            if (!context.session.MarkJoiningRoom(generation)) return;
            Json join = {
                {"room_id", room_id},
                {"display", display.empty() ? uid : display},
                {"media",
                 {{"audio", {{"send", audio_requested}, {"muted", true}}},
                  {"video", {{"send", false}}}}},
                {"policy",
                 {{"talk_mode", talk_mode}, {"media_mode", media_mode}}}};
            context.signaling.Request(
                "room.join", join,
                [this, generation, room_id, media_mode,
                 fail_session, reject_forced_p2p](Json joined) {
                  if (!context.session.IsCurrent(generation)) return;
                  if (!joined.value("ok", false)) {
                    fail_session(ResponseCode(joined),
                                 ResponseMessage(joined));
                    return;
                  }
                  const Json data = joined.value("data", Json::object());
                  if (media_mode == "p2p" &&
                      (data.value("media_mode", std::string()) != "p2p" ||
                       (!data.value("peers", Json::array()).empty() &&
                        !HasP2pAllocation(data)))) {
                    reject_forced_p2p();
                    return;
                  }
                  LOG_INFO("room join ok room={} media_mode={} peers={}",
                           room_id,
                           data.value("media_mode", std::string("sfu")),
                           data.value("peers", Json::array()).size());
                  SessionMediaMode selected_mode =
                      SessionStateMachine::ParseMediaMode(
                          data.value("media_mode", std::string()));
                  if (selected_mode == SessionMediaMode::Unknown) {
                    if (data.contains("p2p") && data["p2p"].is_object()) {
                      selected_mode = SessionMediaMode::P2p;
                    } else if (media_mode == "p2p") {
                      selected_mode = SessionMediaMode::P2p;
                    } else {
                      selected_mode = SessionMediaMode::Sfu;
                    }
                  }
                  if (!context.session.MarkJoined(generation, selected_mode,
                                                  false)) {
                    return;
                  }
                  has_joined_ = true;
                  const std::uint64_t id =
                      context.session.TakeJoinCommand(generation);
                  context.post_to_worker(
                      [this, id, data, generation] {
                        FinalizeJoin(id, data, generation);
                      });
                });
          });
    };

    handlers.on_message = [this, generation, media_mode, reject_forced_p2p](Json message) {
      if (!context.session.IsCurrent(generation)) return;
      const std::string type = message.value("type", std::string());
      const std::string method = message.value("method", std::string());
      const Json data = message.value("data", Json::object());
      if (media_mode == "p2p") {
        const std::string mode =
            data.value("mode", data.value("media_mode", std::string()));
        const bool incompatible =
            method == "sfu.offer" ||
            (method == "room.mediaMode" && mode != "p2p") ||
            (type == "req" && method == "room.mediaMode" &&
             !HasP2pAllocation(data));
        if (incompatible) {
          if (type == "req") {
            context.signaling.Send(signaling::Failure(
                message.value("id", std::string()), 409, "客户端要求强制 P2P，拒绝 SFU"));
          }
          reject_forced_p2p();
          return;
        }
      }
      if (type == "req") {
        const std::string request_id = message.value("id", std::string());
        if (method == "room.mediaMode") {
          context.media.HandleMediaModeRequest(request_id, data, generation);
        } else if (method == "sfu.offer") {
          context.media.HandleSfuOfferRequest(request_id, data, generation);
        } else {
          context.signaling.Send(signaling::Failure(
              request_id, 501, "该客户端尚不支持此请求"));
        }
        return;
      }
      if (context.media.HandleSignalingEvent(method, data, generation)) return;
      if (!method.empty() && message.contains("data")) {
        if (method == "room.peerUpdated" ||
            method == "room.peerJoined") {
          const Json audio = data.value("audio", Json::object());
          LOG_INFO("room peer audio method={} uid={} muted={} speaking={}",
                   method, data.value("uid", std::string()),
                   audio.value("muted", true),
                   audio.value("speaking", false));
        }
        Notify(method, data);
      }
    };

    handlers.on_closed = [this, generation](
                             const signaling::SignalingClient::CloseInfo& info) {
      if (!context.session.IsCurrent(generation)) return;
      if (context.session.snapshot().phase == SessionPhase::Leaving) return;
      if (info.fatal) {
        const std::uint64_t id = context.session.TakeJoinCommand(generation);
        context.session.MarkFailed(generation);
        heartbeat_timer.cancel();
        reconnect_timer.cancel();
        context.post_to_worker([this, generation] {
          if (context.session.IsGeneration(generation)) context.media.Reset();
        });
        if (id != 0) {
          EmitResponse(id, "session.connectAndJoin", false,
                       info.status != 0 ? info.status : 480, "信令连接关闭");
        }
        Notify("session.closed",
               Json{{"handshake_failed", info.handshake_failed},
                    {"fatal", true},
                    {"status", info.status},
                    {"code", info.code}});
        return;
      }
      ScheduleReconnect(generation);
    };

    handlers.on_error = [this, generation](int code, std::string message) {
      if (!context.session.IsCurrent(generation)) return;
      Notify("session.error",
             Json{{"code", code}, {"message", std::move(message)}});
    };

    context.signaling.Connect(
        url, token, std::move(handlers),
        [this, generation, fail_session](int code, std::string message) {
          if (!context.session.IsCurrent(generation)) return;
          if (code == 400) {
            fail_session(code, std::move(message));
          } else {
            ScheduleReconnect(generation);
          }
        });
    };
    connection_attempt_();
  }

  void ScheduleReconnect(std::uint64_t generation) {
    if (!context.session.IsCurrent(generation)) return;
    const auto now = ReconnectController::Clock::now();
    if (!reconnect_controller_.active()) {
      reconnect_controller_.Begin(now, 60);
    }
    const auto decision = reconnect_controller_.Next(now);
    if (decision.expired || !decision.retry) {
      const std::uint64_t id = context.session.TakeJoinCommand(generation);
      context.session.MarkFailed(generation);
      heartbeat_timer.cancel();
      reconnect_timer.cancel();
      context.post_to_worker([this, generation] {
        if (context.session.IsGeneration(generation)) context.media.Reset();
      });
      Notify("session.closed",
             Json{{"reason", "resume_expired"},
                  {"fatal", true},
                  {"message", "会话恢复超时，请重新入房"}});
      if (id != 0) {
        EmitResponse(id, "session.connectAndJoin", false, 408,
                     "会话恢复超时");
      }
      return;
    }
    context.session.MarkReconnecting(generation);
    heartbeat_timer.cancel();
    Notify("session.reconnecting",
           Json{{"attempt", decision.attempt},
                {"delay_seconds", decision.delay_seconds},
                {"room_id", room}});
    reconnect_timer.expires_after(
        std::chrono::seconds(decision.delay_seconds));
    reconnect_timer.async_wait([this, generation](const asio::error_code& error) {
      if (error || !context.session.IsCurrent(generation) ||
          context.session.snapshot().phase != SessionPhase::Reconnecting) {
        return;
      }
      if (connection_attempt_) connection_attempt_();
    });
  }

  void Leave(const EngineCommand& command) {
    std::string current_room;
    const EngineSessionSnapshot session = context.session.snapshot();
    {
      std::lock_guard<std::mutex> lock(mutex);
      current_room = room;
    }
    if (session.phase == SessionPhase::Reconnecting) {
      context.signaling.Post([this] {
        reconnect_timer.cancel();
        reconnect_controller_.Reset();
      });
      context.session.MarkDisconnected();
      context.post_to_worker([this, command] {
        context.media.Reset();
        EmitResponse(command.id, "room.leave", true, 0, {},
                     Json::object());
        Notify("session.closed", Json{{"reason", "local_leave"}});
      });
      return;
    }
    if (session.phase != SessionPhase::Joined || current_room.empty()) {
      context.signaling.Post([this] {
        reconnect_timer.cancel();
        reconnect_controller_.Reset();
      });
      EmitResponse(command.id, command.method, true, 0, {},
                   Json::object());
      return;
    }
    context.signaling.Post([this] { reconnect_timer.cancel(); });
    const std::uint64_t generation = session.generation;
    context.signaling.Request(
        "room.leave", {{"room_id", current_room}},
        [this, id = command.id, generation](Json result) {
          if (!context.session.IsCurrent(generation)) return;
          if (!result.value("ok", false)) {
            EmitResponse(id, "room.leave", false, ResponseCode(result),
                         ResponseMessage(result));
            return;
          }
          if (!context.session.MarkLeaving(generation)) return;
          context.post_to_worker([this, id, generation] {
            if (!context.session.IsGeneration(generation)) return;
            context.session.MarkDisconnected();
            context.media.Reset();
            EmitResponse(id, "room.leave", true, 0, {}, Json::object());
          });
        });
  }

  void Disconnect(const EngineCommand& command) {
    const EngineSessionSnapshot session = context.session.snapshot();
    if (session.phase != SessionPhase::Disconnected) {
      if (session.phase == SessionPhase::Joined) {
        context.session.MarkLeaving(session.generation);
      }
      context.session.MarkDisconnected();
    }
    context.signaling.Post([this] {
      heartbeat_timer.cancel();
      reconnect_timer.cancel();
      reconnect_controller_.Reset();
      context.signaling.Dispose();
    });
    context.post_to_worker([this, command] {
      context.media.Reset();
      EmitResponse(command.id, "session.disconnect", true, 0, {},
                   Json::object());
      Notify("session.closed", Json{{"reason", "local_disconnect"}});
    });
  }

  void RequestControl(const EngineCommand& command,
                      const std::string& method, Json payload) {
    const auto session = context.session.snapshot();
    if (session.phase != SessionPhase::Joined) {
      EmitResponse(command.id, command.method, false, 409,
                   "尚未加入房间");
      return;
    }
    const std::uint64_t generation = session.generation;
    context.signaling.Request(
        method, std::move(payload),
        [this, id = command.id, method, generation](Json result) {
          if (!context.session.IsCurrent(generation)) return;
          if (!result.value("ok", false)) {
            EmitResponse(id, method, false, ResponseCode(result),
                         ResponseMessage(result));
            return;
          }
          EmitResponse(id, method, true, 0, {},
                       result.value("data", Json::object()));
        });
  }

  void RequestFloor(const EngineCommand& command) {
    RequestControl(command, "floor.request", Json::object());
  }

  void ReleaseFloor(const EngineCommand& command) {
    RequestControl(command, "floor.release", Json::object());
  }

  void GrantFloor(const EngineCommand& command) {
    RequestControl(command, "host.grant", command.data);
  }

  void MuteAll(const EngineCommand& command) {
    RequestControl(command, "host.muteAll", command.data);
  }

  void KickMember(const EngineCommand& command) {
    RequestControl(command, "host.kick", command.data);
  }

  void SetPolicy(const EngineCommand& command) {
    RequestControl(command, "host.setPolicy", command.data);
  }

  void SubscribeLevels(const EngineCommand& command) {
    RequestControl(command, "room.subscribeLevels", command.data);
  }

  void RefreshIce(const EngineCommand& command) {
    const auto session = context.session.snapshot();
    if (session.phase != SessionPhase::Joined &&
        session.phase != SessionPhase::SignalingReady) {
      EmitResponse(command.id, command.method, false, 409,
                   "会话尚未就绪");
      return;
    }
    const std::uint64_t generation = session.generation;
    context.signaling.Request(
        "session.refreshIce", Json::object(),
        [this, id = command.id, generation](Json result) {
          if (!context.session.IsCurrent(generation)) return;
          if (!result.value("ok", false)) {
            EmitResponse(id, "session.refreshIce", false,
                         ResponseCode(result), ResponseMessage(result));
            return;
          }
          const Json data = result.value("data", Json::object());
          context.media.SetIceServers(ParseIceServers(
              data.value("ice_servers", Json::array())));
          Notify("session.iceRefreshed", data);
          EmitResponse(id, "session.refreshIce", true, 0, {}, data);
        });
  }

  void RestartIce(const EngineCommand& command) {
    const auto session = context.session.snapshot();
    if (session.phase != SessionPhase::Joined) {
      EmitResponse(command.id, command.method, false, 409,
                   "尚未加入房间");
      return;
    }
    const std::string pc =
        command.data.value("pc", std::string("send"));
    const std::uint64_t generation = session.generation;
    context.signaling.Request(
        "sfu.restartIce", command.data,
        [this, id = command.id, generation, pc](Json result) {
          if (!context.session.IsCurrent(generation)) return;
          if (!result.value("ok", false)) {
            EmitResponse(id, "sfu.restartIce", false,
                         ResponseCode(result), ResponseMessage(result));
            return;
          }
          if (pc == "send") {
            context.media.RestartSfuSend(generation);
          }
          EmitResponse(id, "sfu.restartIce", true, 0, {},
                       result.value("data", Json::object()));
        });
  }

  void ForceReconnect(const EngineCommand& command) {
    const auto session = context.session.snapshot();
    if (session.phase != SessionPhase::Joined &&
        session.phase != SessionPhase::SignalingReady) {
      EmitResponse(command.id, command.method, false, 409,
                   "会话尚未就绪");
      return;
    }
    const std::uint64_t generation = session.generation;
    context.signaling.Post([this, generation] {
      if (!context.session.IsCurrent(generation)) return;
      context.signaling.Abort(1006, "network change");
      ScheduleReconnect(generation);
    });
    EmitResponse(command.id, command.method, true, 0, {},
                 Json{{"scheduled", true}});
  }

  void CancelHeartbeat() {
    heartbeat_timer.cancel();
    reconnect_timer.cancel();
    reconnect_controller_.Reset();
  }

 private:
  void FinalizeJoin(std::uint64_t command_id, const Json& data,
                    std::uint64_t generation) {
    if (!context.session.IsCurrent(generation) ||
        context.session.snapshot().phase != SessionPhase::Joined) {
      return;
    }
    const bool audio_requested = context.media.audio_requested();
    std::string error;
    bool initialized = false;
    if (audio_requested) {
      webrtc_media::MediaError media_error;
      initialized =
          context.media.Initialize(data, generation, &media_error);
      error = media_error.message;
    }
    if (!context.session.SetMediaEnabled(generation, initialized)) return;
    Json response = data;
    response["media_mode"] =
        SessionStateMachine::MediaModeName(context.session.media_mode());
    response["media_enabled"] = initialized;
    response["generation"] = generation;
    if (command_id != 0) {
      EmitResponse(command_id, "session.connectAndJoin", true, 0, {},
                   response);
    }
    Notify("session.ready", response);
    context.media.Start(generation);
    if (!audio_requested) {
      LOG_INFO("join finalized without audio backend=none");
      Notify("media.disabled", Json{{"reason", "backend_none"}});
      return;
    }
    if (!initialized) {
      LOG_ERR("audio media initialization failed error={}", error);
      Notify("media.error",
             Json{{"code", 1710},
                  {"message", "音频媒体初始化失败"},
                  {"detail", error}});
      return;
    }
    LOG_INFO("join finalized media_enabled=true");
    context.signaling.Request(
        "room.subscribeLevels", Json{{"enabled", true}},
        [this, generation](Json result) {
          if (!context.session.IsCurrent(generation)) return;
          if (!result.value("ok", false)) {
            LOG_WARN("room.subscribeLevels failed code={} message={}",
                     ResponseCode(result), ResponseMessage(result));
          }
        });
  }

  void ScheduleHeartbeat(int seconds, std::uint64_t generation) {
    if (!context.session.IsCurrent(generation) ||
        !context.session.signaling_ready()) {
      return;
    }
    heartbeat_seconds = std::clamp(seconds, 1, 30);
    heartbeat_timer.expires_after(std::chrono::seconds(heartbeat_seconds));
    heartbeat_timer.async_wait([this, generation](
                                   const asio::error_code& timer_error) {
      if (timer_error) return;
      if (!context.session.IsCurrent(generation) ||
          !context.session.signaling_ready()) {
        return;
      }
      context.signaling.Request(
          "session.ping", Json::object(), [this, generation](Json result) {
            if (!context.session.IsCurrent(generation)) return;
            if (result.value("ok", false)) return;
            Notify("session.error",
                   Json{{"code", ResponseCode(result)},
                        {"message", ResponseMessage(result)}});
          });
      ScheduleHeartbeat(heartbeat_seconds, generation);
    });
  }

  void EmitResponse(std::uint64_t id, const std::string& method, bool ok,
                    int code, const std::string& message,
                    const Json& data = Json::object()) {
    context.events.EmitResponse(id, method, ok, code, message, data);
  }

  void Notify(const std::string& method, const Json& data) {
    context.events.EmitNotification(method, data);
  }

  Context context;
  std::mutex mutex;
  std::string room;
  std::string display_name;
  std::string talk;
  std::string session_id_;
  bool has_joined_ = false;
  ReconnectController reconnect_controller_;
  int heartbeat_seconds = 15;
  asio::steady_timer heartbeat_timer;
  asio::steady_timer reconnect_timer;
  std::function<void()> connection_attempt_;
};

SessionController::SessionController(Context context)
    : impl_(std::make_unique<Impl>(std::move(context))) {}

SessionController::~SessionController() = default;

void SessionController::ConnectAndJoin(const EngineCommand& command) {
  impl_->ConnectAndJoin(command);
}

void SessionController::Leave(const EngineCommand& command) {
  impl_->Leave(command);
}

void SessionController::Disconnect(const EngineCommand& command) {
  impl_->Disconnect(command);
}

void SessionController::RequestFloor(const EngineCommand& command) {
  impl_->RequestFloor(command);
}

void SessionController::ReleaseFloor(const EngineCommand& command) {
  impl_->ReleaseFloor(command);
}

void SessionController::GrantFloor(const EngineCommand& command) {
  impl_->GrantFloor(command);
}

void SessionController::MuteAll(const EngineCommand& command) {
  impl_->MuteAll(command);
}

void SessionController::KickMember(const EngineCommand& command) {
  impl_->KickMember(command);
}

void SessionController::SetPolicy(const EngineCommand& command) {
  impl_->SetPolicy(command);
}

void SessionController::SubscribeLevels(const EngineCommand& command) {
  impl_->SubscribeLevels(command);
}

void SessionController::RefreshIce(const EngineCommand& command) {
  impl_->RefreshIce(command);
}

void SessionController::RestartIce(const EngineCommand& command) {
  impl_->RestartIce(command);
}

void SessionController::ForceReconnect(const EngineCommand& command) {
  impl_->ForceReconnect(command);
}

void SessionController::CancelHeartbeat() { impl_->CancelHeartbeat(); }

}  // namespace rtcwin::engine
