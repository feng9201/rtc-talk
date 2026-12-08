// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file main.cpp
 * @brief Standalone interop diagnostic; not the production Engine or UI.
 */

#include <poll.h>
#include <unistd.h>

#include <asio.hpp>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <utility>

#include "rtc_client/domain/notifications.h"
#include "rtc_client/domain/session.h"
#include "rtc_client/logging/logger.h"
#include "rtc_client/media/worker.h"
#include "rtc_client/signaling/rpc.h"
#include "rtc_client/signaling/transport.h"
using rtc_client::ExpectedRoomClosed;
using rtc_client::MicrophoneGate;
using rtc_client::RpcPeer;
using rtc_client::RpcResult;
using rtc_client::ServerRequest;
using rtc_client::SessionEvent;
using rtc_client::SessionLifecycle;
using rtc_client::SessionState;
using rtc_client::TransportClose;
using rtc_client::TransportOptions;
using rtc_client::WsTransport;
namespace media = rtc_client::media;
namespace protocol = rtc_client::protocol;
namespace logging = rtc_client::logging;
using Json = protocol::Json;
using Clock = std::chrono::steady_clock;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

namespace {
struct Options {
  TransportOptions transport;
  std::string room, display{"RK signaling probe"};
  std::string log_file{"/tmp/rtc-rk-client/signaling-" +
                       std::to_string(getpid()) + ".log"};
  unsigned duration{3};
  bool signaling_only{false}, token_stdin{false};
  bool audio{false}, unmute{false};
  bool list_audio_devices{false};
  media::AudioOptions audio_options;
};
bool RoomId(const std::string& room) {
  if (room.empty() || room.size() > 64) {
    return false;
  }
  for (unsigned char c : room) {
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.')) {
      return false;
    }
  }
  return true;
}
void Usage() {
  std::cout
      << "rtc-cli --signaling-only --token-stdin --url "
         "wss://host/talk/v1/ws\n"
         "        [--room ID] [--display NAME] [--duration 1..3600] "
         "[--ca-file FILE]\n"
         "        [--log-file FILE] [--development-allow-ws]\n"
         "Or use --audio instead of --signaling-only in a WebRTC build:\n"
         "        --audio-backend alsa|pulse --recording-device ID "
         "--playout-device ID\n"
         "        [--unmute] (default: muted; explicit server authorization "
         "required)\n"
         "        [--playout-gain 0..1] (digital amplitude, default 0.1; no "
         "mixer writes)\n"
         "        [--playout-channels 1|2] (hardware PCM channels, default "
         "1)\n"
         "Or list devices without authentication or opening audio streams:\n"
         "        --list-audio-devices [--audio-backend alsa|pulse] "
         "[--log-file FILE]\n"
#ifdef RTC_ENABLE_TEST_AUDIO
         "        [--development-fake-audio] (synthetic 440Hz; no real "
         "devices)\n"
#endif
         "Video receive is not implemented in this milestone. No video is "
         "sent.\n"
         "Token must be piped on stdin, never supplied as an argument.\n";
}
std::optional<Options> Parse(int argc, char** argv) {
  Options out;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg == "--signaling-only") {
      out.signaling_only = true;
      continue;
    }
    if (arg == "--audio") {
      out.audio = true;
      continue;
    }
    if (arg == "--unmute") {
      out.unmute = true;
      continue;
    }
    if (arg == "--list-audio-devices") {
      out.list_audio_devices = true;
      continue;
    }
#ifdef RTC_ENABLE_TEST_AUDIO
    if (arg == "--development-fake-audio") {
      out.audio_options.backend = "fake";
      continue;
    }
#endif
    if (arg == "--token-stdin") {
      out.token_stdin = true;
      continue;
    }
    if (arg == "--development-allow-ws") {
      out.transport.development_allow_ws = true;
      continue;
    }
    if (i + 1 >= argc) {
      return std::nullopt;
    }
    const std::string value = argv[++i];
    if (arg == "--url") {
      out.transport.url = value;
    } else if (arg == "--room") {
      out.room = value;
    } else if (arg == "--display") {
      out.display = value;
    } else if (arg == "--ca-file") {
      out.transport.ca_file = value;
    } else if (arg == "--log-file") {
      out.log_file = value;
    } else if (arg == "--audio-backend") {
      if (value != "alsa" && value != "pulse") {
        return std::nullopt;
      }
      out.audio_options.backend = value;
    } else if (arg == "--recording-device") {
      out.audio_options.recording_device = value;
    } else if (arg == "--playout-device") {
      out.audio_options.playout_device = value;
    } else if (arg == "--playout-channels") {
      if (value != "1" && value != "2") {
        return std::nullopt;
      }
      out.audio_options.playout_channels = value == "2" ? 2u : 1u;
    } else if (arg == "--playout-gain") {
      char* end = nullptr;
      errno = 0;
      const double gain = std::strtod(value.c_str(), &end);
      if (end == value.c_str() || end != value.c_str() + value.size() ||
          errno == ERANGE || !media::ValidPlayoutGain(gain)) {
        return std::nullopt;
      }
      out.audio_options.playout_gain = gain;
    } else if (arg == "--duration") {
      unsigned seconds = 0;
      const auto parsed =
          std::from_chars(value.data(), value.data() + value.size(), seconds);
      if (parsed.ec != std::errc{} ||
          parsed.ptr != value.data() + value.size() || seconds < 1 ||
          seconds > 3600) {
        return std::nullopt;
      }
      out.duration = seconds;
    } else {
      return std::nullopt;
    }
  }
  if (out.list_audio_devices) {
#ifndef RTC_WITH_WEBRTC
    return std::nullopt;
#endif
    if (out.audio || out.signaling_only || out.unmute || out.token_stdin ||
        !out.room.empty() || !out.transport.url.empty()) {
      return std::nullopt;
    }
    return out;
  }
  if (out.signaling_only == out.audio || !out.token_stdin ||
      !WsTransport::ValidOptions(out.transport) ||
      (!out.room.empty() && !RoomId(out.room)) || out.display.size() > 64) {
    return std::nullopt;
  }
  if (out.unmute && !out.audio) {
    return std::nullopt;
  }
  if (out.audio && out.room.empty()) {
    return std::nullopt;
  }
#ifndef RTC_WITH_WEBRTC
  if (out.audio) {
    return std::nullopt;
  }
#endif
  return out;
}
std::optional<std::string> ReadToken() {
  if (isatty(STDIN_FILENO)) {
    return std::nullopt;
  }
  std::string token;
  const auto deadline = Clock::now() + 8s;
  char c;
  for (;;) {
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                              Clock::now());
    if (remaining.count() <= 0) {
      return std::nullopt;
    }
    pollfd input{STDIN_FILENO, POLLIN, 0};
    const auto ready = poll(&input, 1, static_cast<int>(remaining.count()));
    if (ready < 0 && errno == EINTR) {
      continue;
    }
    if (ready <= 0) {
      return std::nullopt;
    }
    const auto bytes = read(STDIN_FILENO, &c, 1);
    if (bytes == 0) {
      break;
    }
    if (bytes < 0 && errno == EINTR) {
      continue;
    }
    if (bytes < 0) {
      return std::nullopt;
    }
    if (c == '\n') {
      break;
    }
    if (token.size() >= 8192 || static_cast<unsigned char>(c) < 0x21 ||
        static_cast<unsigned char>(c) > 0x7e) {
      return std::nullopt;
    }
    token += c;
  }
  if (token.empty()) {
    return std::nullopt;
  }
  return token;
}

// Diagnostic harness ONLY, independently built outside the product graph.
// This Probe is not the production Engine, application API or UI backend.
class Probe final {
 public:
  explicit Probe(Options options)
      : options_(std::move(options)),
        logger_(options_.log_file),
        transport_(io_),
        rpc_([this](const std::string& text) { return transport_.Send(text); }),
        tick_(io_),
        heartbeat_(io_),
        stay_(io_),
        overall_(io_),
        stats_(io_),
        signals_(io_, SIGINT, SIGTERM) {
#ifdef RTC_WITH_WEBRTC
    if (options_.audio) {
      audio_ = media::AudioWorker::Create(
          io_.get_executor(), gate_,
          [this](std::string name, Json data) {
            if (!ending_) {
              Event(name.c_str(), std::move(data));
            }
          },
          media::MakeWebRtcAudio);
    }
#endif
    rpc_.SetHandlers(
        [this](const ServerRequest& request) {
          if (audio_ && request.method == "sfu.offer" &&
              (lifecycle_.state() == SessionState::kJoining ||
               lifecycle_.state() == SessionState::kJoined)) {
            try {
              const auto sdp = request.data.at("sdp").get<std::string>();
              const auto count =
                  request.data.value("consumers", Json::array()).size();
              if (!audio_->Submit(
                      [sdp](media::Audio& m) { return m.Answer(sdp); },
                      [this, request, count](media::Result result) {
                        if (ending_ ||
                            lifecycle_.state() == SessionState::kLeaving) {
                          return;
                        }
                        if (!rpc_.Respond(
                                request,
                                {result.code == 0, result.code, result.data},
                                Clock::now())) {
                          Fail(504);
                          return;
                        }
                        Event("media.subscribed",
                              {{"ok", result.code == 0},
                               {"code", result.code},
                               {"consumer_count", count},
                               {"audio_receivers",
                                result.data.value("audio_receivers", 0u)},
                               {"video_rejected",
                                result.data.value("video_rejected", 0u)}});
                        if (result.code != 0) {
                          Fail(result.code);
                        }
                      })) {
                rpc_.Respond(request, {false, 429, Json::object()},
                             Clock::now());
              }
            } catch (...) {
              rpc_.Respond(request, {false, 400, Json::object()}, Clock::now());
            }
            return;
          }
          const auto code = request.method == "sfu.offer" ? 488 : 501;
          rpc_.Respond(request, {false, code, Json::object()}, Clock::now());
          Event("media.unavailable",
                {{"code", code}, {"reason", "signaling_only"}});
          media_requested_ = true;
        },
        [this](const protocol::Message& message) {
          if (message.method == "media.forceMute" ||
              message.method == "floor.revoked" ||
              message.method == "room.policyChanged") {
            gate_->Close();
            if (audio_ &&
                !audio_->Submit([](media::Audio& m) { return m.Mute(true); },
                                [this](media::Result result) {
                                  if (!ending_ && result.code != 0) {
                                    Fail(result.code);
                                  }
                                })) {
              Fail(429);
            }
            Event("audio.muted", {{"muted", true}});
          }
          if (message.method == "session.kicked") {
            Fail(403);
          } else if (message.method == "room.closed") {
            const auto reason = message.data.find("reason");
            if (reason == message.data.end() || !reason->is_string()) {
              Fail(400);
              return;
            }
            if (!ExpectedRoomClosed(lifecycle_.state(),
                                    reason->get<std::string>())) {
              Event("room.closed");
              Fail(409);
            }
          }
        });
  }
  int Run(std::string token) {
    if (options_.audio && !audio_) {
      return 2;
    }
    lifecycle_.Apply(SessionEvent::kConnect);
    const auto connecting = lifecycle_.stamp();
    signals_.async_wait([this](const asio::error_code& ec, int) {
      if (!ec) {
        exit_code_ = 130;
        Shutdown();
      }
    });
    overall_.expires_after(std::chrono::seconds(options_.duration + 45));
    overall_.async_wait([this](const asio::error_code& ec) {
      if (!ec) {
        gate_->Close();
        if (audio_) {
          audio_->Stop();
        }
        exit_code_ = 2;
        Event("error", {{"code", 504}});
        io_.stop();
      }
    });
    Tick();
    Event("session.connecting");
    const bool accepted = transport_.Connect(
        options_.transport, std::move(token),
        {[this, connecting] {
           if (!lifecycle_.Complete(connecting, SessionEvent::kTransportOpen)) {
             return;
           }
           Event("session.authenticating");
           Call("session.hello",
                {{"client",
                  {{"platform", "linux"},
                   {"version", "0.1.0"},
                   {"sdk", audio_ ? "webrtc-m146" : "signaling-only"}}},
                 {"caps",
                  {{"audio",
                    {{"codecs", audio_ ? Json::array({"opus"}) : Json::array()},
                     {"aec", audio_ && options_.audio_options.backend != "fake"
                                 ? "webrtc"
                                 : "none"}}},
                   {"video", {{"codecs", Json::array()}, {"max_recv", 0}}},
                   {"p2p", false},
                   {"p2p_video", false},
                   {"sfu_sdp", "unified-plan"}}}},
                [this](const Json& data) { Ready(data); });
         },
         [this](std::string text) {
           const auto message = protocol::Decode(text);
           if (!message) {
             Fail(400);
             return;
           }
           rpc_.Receive(*message, Clock::now());
         },
         [this](TransportClose close) {
           gate_->Close();
           if (audio_) {
             audio_->Stop();
           }
           if (!ending_) {
             exit_code_ = 2;
             Event("error",
                   {{"code", 480}, {"http_status", close.http_status}});
           }
           rpc_.Close();
           Event("session.closed", {{"close_code", close.close_code}});
           io_.stop();
         }});
    if (!accepted) {
      ending_ = true;
      exit_code_ = 2;
      io_.stop();
      Event("error", {{"code", 400}});
    }
    io_.run();
    return exit_code_ ? exit_code_ : media_requested_ ? 3 : 0;
  }

 private:
  void Event(const char* name, Json data = Json::object()) {
    data["signaling_only"] = options_.signaling_only;
    std::cout << Json({{"schema", 1},
                       {"sequence", ++event_sequence_},
                       {"generation", lifecycle_.stamp().generation},
                       {"name", name},
                       {"data", std::move(data)}})
                     .dump()
              << std::endl;
    logging::Emit(logging::Level::kInfo, name,
                  {{"generation", lifecycle_.stamp().generation}});
  }
  void Call(const std::string& method, const Json& data,
            std::function<void(const Json&)> success) {
    const auto stamp = lifecycle_.stamp();
    auto id = rpc_.Begin(
        method, data,
        [this, stamp, success = std::move(success)](RpcResult result) {
          if (ending_ || !lifecycle_.Accepts(stamp)) {
            return;
          }
          if (!result.ok) {
            Fail(result.code);
            return;
          }
          try {
            success(result.data);
          } catch (...) {
            Fail(400);
          }
        },
        Clock::now(), method.rfind("sfu.", 0) == 0 ? 15s : 10s);
    if (id.empty()) {
      Fail(429);
    }
  }
  void Ready(const Json& data) {
    if (!data.at("session_id").is_string() || !data.at("uid").is_string()) {
      Fail(400);
      return;
    }
    const auto seconds = data.value("heartbeat_interval", 15);
    if (seconds < 1 || seconds > 30) {
      Fail(400);
      return;
    }
    heartbeat_seconds_ = seconds;
    lifecycle_.Apply(SessionEvent::kHelloNew);
    Event("session.ready");
    Heartbeat();
    if (audio_) {
      if (!audio_->Initialize(
              options_.audio_options, data.value("ice_servers", Json::array()),
              [this](media::Result result) {
                if (ending_) {
                  return;
                }
                if (result.code != 0) {
                  Fail(result.code);
                  return;
                }
                Event("audio.ready",
                      {{"backend", options_.audio_options.backend},
                       {"muted", true},
                       {"playout_gain", options_.audio_options.playout_gain},
                       {"playout_channels",
                        options_.audio_options.playout_channels}});
                Join();
              })) {
        Fail(429);
      }
    } else {
      Join();
    }
  }
  void Join() {
    if (options_.room.empty()) {
      Stay();
    } else {
      lifecycle_.Apply(SessionEvent::kJoin);
      Call("room.join",
           {{"room_id", options_.room},
            {"display", options_.display},
            {"media",
             {{"audio", {{"send", bool(audio_)}, {"muted", true}}},
              {"video", {{"send", false}}}}},
            {"policy", {{"media_mode", "sfu"}, {"talk_mode", "free"}}}},
           [this](const Json& result) {
             if (result.at("room").at("room_id") != options_.room ||
                 result.value("media_mode", "") != "sfu") {
               Fail(488);
               return;
             }
             lifecycle_.Apply(SessionEvent::kJoinOk);
             Event(
                 "room.joined",
                 {{"peer_count", result.value("peers", Json::array()).size()}});
             if (audio_) {
               Publish();
             } else {
               Stay();
             }
           });
    }
  }
  void Publish() {
    if (!audio_->Submit(
            [](media::Audio& m) { return m.Offer(); },
            [this](media::Result offer) {
              if (ending_) {
                return;
              }
              if (offer.code != 0) {
                Fail(offer.code);
                return;
              }
              Call("sfu.publish", offer.data, [this](const Json& answer) {
                const auto sdp = answer.at("sdp").get<std::string>();
                if (!audio_->Submit(
                        [sdp](media::Audio& m) { return m.Accept(sdp); },
                        [this](media::Result applied) {
                          if (ending_) {
                            return;
                          }
                          if (applied.code != 0) {
                            Fail(applied.code);
                            return;
                          }
                          Event("audio.published", {{"muted", true}});
                          if (options_.unmute) {
                            Unmute();
                          } else {
                            CollectStats();
                            Stay();
                          }
                        })) {
                  Fail(429);
                }
              });
            })) {
      Fail(429);
    }
  }
  void Unmute() {
    const auto ticket = gate_->BeginOpenRequest();
    Call("media.setMute", {{"source", "mic"}, {"muted", false}},
         [this, ticket](const Json&) {
           if (!audio_->Submit([](media::Audio& m) { return m.Mute(false); },
                               [this, ticket](media::Result result) {
                                 if (ending_) {
                                   return;
                                 }
                                 if (result.code != 0) {
                                   Fail(result.code);
                                   return;
                                 }
                                 const bool opened =
                                     gate_->OpenIfCurrent(ticket);
                                 Event("audio.muted", {{"muted", !opened}});
                                 CollectStats();
                                 Stay();
                               })) {
             Fail(429);
           }
         });
  }
  void CollectStats() {
    stats_.expires_after(2s);
    stats_.async_wait([this](const asio::error_code& ec) {
      if (ec || ending_ || lifecycle_.state() != SessionState::kJoined) {
        return;
      }
      if (!audio_->Submit(
              [](media::Audio& m) { return m.Stats(); },
              [this](media::Result result) {
                if (ending_ || lifecycle_.state() != SessionState::kJoined) {
                  return;
                }
                if (result.code != 0) {
                  Fail(result.code);
                  return;
                }
                const auto& device = result.data.at("audio_device");
                const bool recording = device.at("recording").get<bool>();
                const bool playing = device.at("playing").get<bool>();
                if (!media::DeviceRunning(
                        gate_->is_open(),
                        device.at("receiving_tracks").get<int>() > 0, recording,
                        playing)) {
                  const bool capture_failed = gate_->is_open() && !recording;
                  gate_->Close();
                  Event("audio.device.failed",
                        {{"code", 503},
                         {"reason", capture_failed ? "capture_unavailable"
                                                   : "playout_unavailable"}});
                  Fail(503);
                  return;
                }
                Event("audio.stats", std::move(result.data));
                CollectStats();
              })) {
        Fail(429);
      }
    });
  }
  void Stay() {
    stay_.expires_after(std::chrono::seconds(options_.duration));
    stay_.async_wait([this](const asio::error_code& ec) {
      if (ec || ending_) {
        return;
      }
      heartbeat_.cancel();
      gate_->Close();
      stats_.cancel();
      if (audio_) {
        audio_->Stop();
      }
      if (lifecycle_.state() == SessionState::kJoined) {
        lifecycle_.Apply(SessionEvent::kLeave);
        Call("room.leave", {{"room_id", options_.room}}, [this](const Json&) {
          lifecycle_.Apply(SessionEvent::kLeaveOk);
          Event("room.left");
          Bye();
        });
      } else {
        Bye();
      }
    });
  }
  void Bye() {
    Call("session.bye", Json::object(), [this](const Json&) {
      Event("session.bye");
      Shutdown();
    });
  }
  void Heartbeat() {
    heartbeat_.expires_after(std::chrono::seconds(heartbeat_seconds_));
    heartbeat_.async_wait([this](const asio::error_code& ec) {
      if (!ec && !ending_) {
        Call("session.ping", Json::object(),
             [this](const Json&) { Heartbeat(); });
      }
    });
  }
  void Tick() {
    tick_.expires_after(25ms);
    tick_.async_wait([this](const asio::error_code& ec) {
      if (!ec && !ending_) {
        rpc_.Tick(Clock::now());
        Tick();
      }
    });
  }
  void Fail(int code) {
    if (!ending_) {
      exit_code_ = 2;
      Event("error", {{"code", code}});
      Shutdown();
    }
  }
  void Shutdown() {
    if (ending_) {
      return;
    }
    ending_ = true;
    gate_->Close();
    if (audio_) {
      audio_->Stop();
    }
    lifecycle_.Apply(SessionEvent::kStop);
    tick_.cancel();
    heartbeat_.cancel();
    stay_.cancel();
    stats_.cancel();
    signals_.cancel();
    rpc_.Close();
    transport_.Close();
    // The bounded close timer or the overall guard remains active until the
    // closed callback stops io. No infinite shutdown wait or forced thread
    // kill.
  }
  Options options_;
  logging::Runtime logger_;
  asio::io_context io_;
  WsTransport transport_;
  RpcPeer rpc_;
  SessionLifecycle lifecycle_;
  asio::steady_timer tick_, heartbeat_, stay_, overall_, stats_;
  asio::signal_set signals_;
  std::shared_ptr<MicrophoneGate> gate_ = std::make_shared<MicrophoneGate>();
  std::unique_ptr<media::AudioWorker> audio_;
  unsigned heartbeat_seconds_{15};
  std::uint64_t event_sequence_{};
  bool ending_{false}, media_requested_{false};
  int exit_code_{};
};
}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && std::string(argv[1]) == "--help") {
    Usage();
    return 0;
  }
  try {
    auto parsed_options = Parse(argc, argv);
    if (!parsed_options) {
      std::cerr << "rtc-cli: invalid options; use --help\n";
      return 2;
    }
    Options options = std::move(*parsed_options);
#ifdef RTC_WITH_WEBRTC
    if (options.list_audio_devices) {
      logging::Runtime logger(options.log_file);
      auto gate = std::make_shared<MicrophoneGate>();
      auto audio = media::MakeWebRtcAudio(options.audio_options, Json::array(),
                                          gate, [](std::string, Json) {});
      if (!audio) {
        return 2;
      }
      const media::Result devices = audio->Devices();
      if (devices.code != 0) {
        return 2;
      }
      std::cout << Json({{"schema", 1},
                         {"backend", options.audio_options.backend},
                         {"devices", devices.data}})
                       .dump()
                << std::endl;
      return 0;
    }
#endif
    auto token = ReadToken();
    if (!token) {
      std::cerr << "rtc-cli: invalid token input\n";
      return 2;
    }
    Probe probe(std::move(options));
    return probe.Run(std::move(*token));
  } catch (...) {
    std::cerr << "rtc-cli: invalid options/input or initialization failure; "
                 "use --help\n";
    return 2;
  }
}
