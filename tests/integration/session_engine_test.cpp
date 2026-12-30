// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_engine_test.cpp
 *  @brief Real loopback WS/WSS engine workflows, cancellation and cleanup.
 */

#include "rtc_client/engine/session_engine.h"

#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <future>
#include <iostream>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include <asio/buffer.hpp>
#include <asio/io_context.hpp>
#include <asio/post.hpp>
#include <asio/write.hpp>
#include <websocketpp/config/asio.hpp>
#include <websocketpp/config/asio_no_tls.hpp>
#include <websocketpp/server.hpp>

#include "auto_backend_fixture.h"
#include "p2p_backend_fixture.h"
#include "rtc_client/application/credentials.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/client_api.h"
#include "rtc_client/client_gateway/session_runtime.h"
#include "rtc_client/engine/settings.h"
#include "rtc_client/frontend/session_host.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/media/receiver.h"
#include "rtc_client/platform/termination.h"
#include "rtc_client/protocol/message.h"
#include "test.h"
#include "tls_fixture.h"

namespace app = rtc_client::application;
namespace eng = rtc_client::engine;
namespace protocol = rtc_client::protocol;
using Json = protocol::Json;
using Clock = std::chrono::steady_clock;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

namespace {
enum class ResumeCase {
  kExpired,
  kMatch,
  kMissing,
  kWrong,
  kLostJoin,
  kSilentJoin,
  kShortTtl,
  kNotJoined
};
struct Behavior {
  ResumeCase resume = ResumeCase::kExpired;
  std::string join_mode = "sfu";
  bool expect_sfu_policy = false;
  bool sfu_only_media = false;
  bool lose_first_resume = false;
  bool ping_failures = false;
  int mode_shape = 0;
  bool p2p = false;
  bool auto_cycle = false;
  bool p2p_offerer = false;
  bool p2p_early = false;
  bool p2p_solo = false;
  bool p2p_switch_sfu = false;
  bool p2p_video = false;
  bool reject_auth = false;
  bool invalid_hello = false;
  bool hold_hello = false;
  bool hold_join = false;
  bool hold_bye = false;
  bool drop_on_join = false;
  bool reject_join = false;
  bool batch_bye_close = false;
  bool offer_before_join = false;
  bool reject_answer = false;
  bool cancel_answer = false;
  bool presence_events = false;
  int identity_status = 200;
  bool identity_invalid = false;
  bool identity_large = false;
};

/** Explicit test credential source, scoped to exactly one loopback endpoint. */
class Credentials final : public app::TokenProvider {
 public:
  explicit Credentials(std::string endpoint) : endpoint_(std::move(endpoint)) {}
  std::optional<std::string> CachedToken(
      const std::string& endpoint) const override {
    ++requests_;
    return endpoint == endpoint_ ? std::optional<std::string>{"fixture-token"}
                                 : std::nullopt;
  }
  int requests() const { return requests_.load(); }

 private:
  const std::string endpoint_;
  mutable std::atomic<int> requests_{0};
};

/**
 * Test-only protocol authority over real sockets. A bare socket close does NOT
 * remove its retained membership; tests must observe leave/bye, not assume it.
 */
template <typename Config>
class LoopbackServer final {
 public:
  explicit LoopbackServer(Behavior behavior = {}) : behavior_(behavior) {
    server_.clear_access_channels(websocketpp::log::alevel::all);
    server_.clear_error_channels(websocketpp::log::elevel::all);
    server_.init_asio(&io_);
    if constexpr (std::is_same_v<Config, websocketpp::config::asio_tls>) {
      const auto context = tls_.ServerContext();
      server_.set_tls_init_handler([context](auto) { return context; });
    }
    server_.set_validate_handler([this](auto handle) {
      const auto connection = server_.get_con_from_hdl(handle);
      if (behavior_.reject_auth ||
          connection->get_request_header("Authorization") !=
              "Bearer fixture-token") {
        connection->set_status(websocketpp::http::status_code::unauthorized);
        return false;
      }
      connection->select_subprotocol("talk.v1.json");
      return true;
    });
    server_.set_message_handler([this](auto handle, auto message) {
      const auto decoded = protocol::Decode(message->get_payload());
      CHECK(decoded);
      if (behavior_.sfu_only_media &&
          decoded->kind == protocol::Kind::kResponse) {
        std::lock_guard<std::mutex> lock(mutex_);
        CHECK(decoded->ok && decoded->data.at("sdp") == "sfu-answer");
        methods_.push_back(decoded->id);
        if (decoded->id.rfind("ice-", 0) == 0)
          methods_.push_back("ice.answer");
        return;
      }
      if (behavior_.offer_before_join &&
          decoded->kind == protocol::Kind::kResponse) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (behavior_.cancel_answer) {
          CHECK(!decoded->ok && decoded->error_code == 487);
          methods_.push_back("sfu.cancelled");
          return;
        }
        if (behavior_.reject_answer) {
          CHECK(!decoded->ok && decoded->error_code == 488);
          methods_.push_back("sfu.rejected");
          return;
        }
        CHECK(decoded->id == "fixture-offer-" + std::to_string(offers_) &&
              decoded->data.at("sdp") == "fixture-answer");
        methods_.push_back("sfu.answer");
        CHECK(held_join_);
        Send(handle, *held_join_,
             {{"room", {{"room_id", room_}}},
              {"media_mode", "sfu"},
              {"peers", Json::array()}});
        held_join_.reset();
        return;
      }
      if (behavior_.p2p && decoded->kind == protocol::Kind::kResponse) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (decoded->id == "auto-sfu") {
          CHECK(decoded->ok);
          methods_.push_back("auto.sfu-ready");
          server_.send(
              handle,
              protocol::Notification("p2p.close", {{"session", "fixture-p2p"}}),
              websocketpp::frame::opcode::text);
        } else if (decoded->id == "auto-offer") {
          CHECK(decoded->ok && decoded->data.at("sdp") == "sfu-answer");
          methods_.push_back("auto.sfu-answer");
        } else if (decoded->id == "p2p-to-sfu") {
          CHECK(!decoded->ok && decoded->error_code == 409);
          methods_.push_back("p2p.sfu-conflict");
        } else {
          CHECK(decoded->id == "p2p-start" && decoded->ok);
          methods_.push_back("p2p.mode-accepted");
        }
        return;
      }
      CHECK(decoded->kind == protocol::Kind::kRequest ||
            (behavior_.p2p && decoded->kind == protocol::Kind::kNotification));
      Handle(handle, *decoded);
    });
    server_.set_http_handler([this](auto handle) {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto connection = server_.get_con_from_hdl(handle);
      CHECK(connection->get_resource() ==
            "/dev/token?uid=fixture-user&rooms=fixture-room&ttl=3600");
      methods_.push_back("dev.token");
      connection->set_status(static_cast<websocketpp::http::status_code::value>(
          behavior_.identity_status));
      connection->append_header("Content-Type", "application/json");
      if (behavior_.identity_status == 302) {
        connection->append_header("Location", "http://127.0.0.1:1/no-redirect");
      }
      const auto expiry =
          std::chrono::duration_cast<std::chrono::seconds>(
              std::chrono::system_clock::now().time_since_epoch())
              .count() +
          60;
      auto body = Json{
          {"token", "fixture-token"},
          {"uid", "fixture-user"},
          {"exp",
           expiry}}.dump();
      if (behavior_.identity_invalid) {
        body =
            R"({"token":"bad","token":"fixture-token","uid":"fixture-user","exp":1})";
      }
      if (behavior_.identity_large) {
        body = std::string(16385, 'x');
      }
      connection->set_body(body);
    });
    server_.listen({asio::ip::address_v4::loopback(), 0});
    websocketpp::lib::error_code error;
    const auto port = server_.get_local_endpoint(error).port();
    CHECK(!error && port != 0);
    constexpr bool secure =
        std::is_same_v<Config, websocketpp::config::asio_tls>;
    endpoint_ = std::string(secure ? "wss://localhost:" : "ws://127.0.0.1:") +
                std::to_string(port) + "/talk/v1/ws";
    server_.start_accept();
    thread_ = std::thread([this] { io_.run(); });
  }

  ~LoopbackServer() {
    asio::post(io_, [this] { io_.stop(); });
    thread_.join();
  }
  LoopbackServer(const LoopbackServer&) = delete;
  LoopbackServer& operator=(const LoopbackServer&) = delete;
  LoopbackServer(LoopbackServer&&) = delete;
  LoopbackServer& operator=(LoopbackServer&&) = delete;
  eng::SessionEngineOptions options() const {
    eng::SessionEngineOptions options;
    options.endpoint = endpoint_;
    options.ca_file = tls_.CaFile();
    options.development_allow_ws =
        !std::is_same_v<Config, websocketpp::config::asio_tls>;
    options.control.action_timeout =
        behavior_.resume == ResumeCase::kShortTtl ? 8000ms : 500ms;
    options.control.shutdown_timeout = 1200ms;
    return options;
  }
  unsigned Count(const std::string& method) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return static_cast<unsigned>(
        std::count(methods_.begin(), methods_.end(), method));
  }
  void Disconnect(unsigned short code = 1001, bool notify = false) {
    asio::post(io_, [this, code, notify] {
      if (notify)
        server_.send(peer_handle_,
                     protocol::Notification(
                         "session.kicked",
                         {{"reason", code == 4003 ? "kicked" : "replaced"}}),
                     websocketpp::frame::opcode::text);
      websocketpp::lib::error_code error;
      server_.close(peer_handle_, code, "client recovery fixture", error);
      CHECK(!error);
    });
  }
  bool Saw(const std::string& method) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::find(methods_.begin(), methods_.end(), method) !=
           methods_.end();
  }
  void Reoffer(const std::string& id) {
    asio::post(io_, [this, id] {
      server_.send(peer_handle_,
                   protocol::Request(
                       id, "sfu.offer",
                       {{"sdp", "sfu-offer"}, {"consumers", Json::array()}}),
                   websocketpp::frame::opcode::text);
    });
  }
  void SwitchToSfu() {
    asio::post(io_, [this] {
      server_.send(
          peer_handle_,
          protocol::Notification("room.peerJoined",
                                 {{"uid", "third"}, {"display", "Third"}}),
          websocketpp::frame::opcode::text);
      server_.send(
          peer_handle_,
          protocol::Request("auto-sfu", "room.mediaMode", {{"mode", "sfu"}}),
          websocketpp::frame::opcode::text);
    });
  }
  void UpdateP2pSources(bool camera, bool screen) {
    asio::post(io_, [this, camera, screen] {
      server_.send(peer_handle_,
                   protocol::Notification(
                       "room.peerUpdated",
                       {{"uid", "fixture-peer"},
                        {"video", {{"camera", camera}, {"screen", screen}}}}),
                   websocketpp::frame::opcode::text);
    });
  }
  void StartP2p() {
    asio::post(io_, [this] {
      std::lock_guard<std::mutex> lock(mutex_);
      server_.send(
          peer_handle_,
          protocol::Notification("room.peerJoined", {{"uid", "fixture-peer"},
                                                     {"display", "Peer"}}),
          websocketpp::frame::opcode::text);
      auto assignment = Assignment();
      assignment["mode"] = "p2p";
      server_.send(peer_handle_,
                   protocol::Request("p2p-start", "room.mediaMode", assignment),
                   websocketpp::frame::opcode::text);
      RemoteP2p(peer_handle_);
    });
  }
  bool retained_member() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return member_;
  }
  std::vector<std::string> methods() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return methods_;
  }

 private:
  Json Assignment() const {
    return {{"p2p",
             {{"session", "fixture-p2p"},
              {"peer", "fixture-peer"},
              {"role", behavior_.p2p_offerer ? "offerer" : "answerer"}}},
            {"p2p_video", behavior_.p2p_video}};
  }
  void RemoteP2p(websocketpp::connection_hdl handle) {
    server_.send(handle,
                 protocol::Notification("p2p.candidate",
                                        {{"session", "fixture-p2p"},
                                         {"from", "fixture-peer"},
                                         {"candidate", "remote-candidate"},
                                         {"sdp_mid", "0"},
                                         {"sdp_mline_index", 0}}),
                 websocketpp::frame::opcode::text);
    if (!behavior_.p2p_offerer) {
      server_.send(
          handle,
          protocol::Notification("p2p.offer", {{"session", "fixture-p2p"},
                                               {"from", "fixture-peer"},
                                               {"sdp", "remote-offer"}}),
          websocketpp::frame::opcode::text);
    }
  }
  void Send(websocketpp::connection_hdl handle,
            const protocol::Message& request, const Json& data) {
    server_.send(handle, protocol::Success(request.id, data),
                 websocketpp::frame::opcode::text);
  }

  void Handle(websocketpp::connection_hdl handle,
              const protocol::Message& request) {
    std::lock_guard<std::mutex> lock(mutex_);
    methods_.push_back(request.method);
    if (request.method == "sfu.restartIce") {
      CHECK((behavior_.auto_cycle || behavior_.sfu_only_media) &&
            request.data.at("pc") == "recv");
      Send(handle, request, Json::object());
      server_.send(handle,
                   protocol::Request(
                       behavior_.sfu_only_media
                           ? "ice-" + std::to_string(methods_.size())
                           : "auto-offer",
                       "sfu.offer",
                       {{"sdp", "sfu-offer"}, {"consumers", Json::array()}}),
                   websocketpp::frame::opcode::text);
      return;
    }
    if (request.method == "session.hello") {
      CHECK(request.data.at("caps").at("audio").at("codecs") ==
            (behavior_.offer_before_join || behavior_.p2p ||
                     behavior_.sfu_only_media
                 ? Json::array({"opus"})
                 : Json::array()));
      CHECK(request.data.at("caps").at("video").at("max_recv") ==
            (behavior_.p2p_video ? 2 : 0));
      CHECK(request.data.at("caps").at("p2p") == behavior_.p2p);
      if (behavior_.p2p_video) {
        CHECK(request.data.at("caps").at("video").at("codecs") ==
              Json::array({{{"name", "h264"}, {"hw", false}}}));
      }
      if (request.data.contains("resume")) {
        CHECK(request.data.at("resume").at("session_id") == "fixture-session");
        methods_.push_back("resume");
        if (behavior_.resume == ResumeCase::kShortTtl)
          return;
        if (behavior_.lose_first_resume &&
            std::count(methods_.begin(), methods_.end(), "resume") == 1)
          return;
        if (behavior_.resume != ResumeCase::kExpired) {
          peer_handle_ = handle;
          Json result{{"session_id", "fixture-session"},
                      {"uid", "fixture-user"},
                      {"heartbeat_interval", 1},
                      {"resumed", true}};
          if (behavior_.resume != ResumeCase::kMissing &&
              behavior_.resume != ResumeCase::kNotJoined)
            result["room"] = {
                {"room",
                 {{"room_id",
                   behavior_.resume == ResumeCase::kWrong ? "wrong" : room_}}},
                {"media_mode", "sfu"},
                {"peers", Json::array({{{"uid", "resumed-peer"}}})}};
          Send(handle, request, result);
          return;
        }
      }
      if (!behavior_.hold_hello) {
        Send(handle, request,
             behavior_.invalid_hello
                 ? Json{{"session_id", 7}}
                 : Json{{"session_id", "fixture-session"},
                        {"uid", "fixture-user"},
                        {"heartbeat_interval", 1},
                        {"resume_ttl",
                         behavior_.resume == ResumeCase::kShortTtl ? 2 : 60},
                        {"resumed", false}});
      }
    } else if (request.method == "room.join") {
      peer_handle_ = handle;
      if (behavior_.p2p) {
        if (behavior_.auto_cycle) {
          CHECK(!request.data.contains("policy"));
        } else {
          CHECK(request.data.at("policy").at("media_mode") == "p2p");
        }
      } else if (behavior_.expect_sfu_policy) {
        CHECK(request.data.at("policy").at("media_mode") == "sfu");
      } else {
        CHECK(!request.data.contains("policy"));
      }
      CHECK(request.data.at("media").at("audio").at("send") == false);
      CHECK(request.data.at("media").at("video").at("send") == false);
      room_ = request.data.at("room_id").get<std::string>();
      if (behavior_.reject_join) {
        server_.send(handle, protocol::Failure(request.id, 403),
                     websocketpp::frame::opcode::text);
        return;
      }
      member_ = true;
      if (behavior_.resume == ResumeCase::kSilentJoin &&
          std::count(methods_.begin(), methods_.end(), "room.join") == 1)
        return;
      if ((behavior_.resume == ResumeCase::kLostJoin ||
           behavior_.resume == ResumeCase::kNotJoined) &&
          std::count(methods_.begin(), methods_.end(), "room.join") == 1) {
        server_.close(handle, websocketpp::close::status::going_away,
                      "lost response");
        return;
      }
      if (behavior_.p2p) {
        if (behavior_.p2p_early && !behavior_.p2p_solo) {
          RemoteP2p(handle);
        }
        auto response = Assignment();
        response["room"] = {{"room_id", room_}};
        response["media_mode"] = behavior_.p2p_solo ? "sfu" : "p2p";
        response["peers"] =
            behavior_.p2p_solo
                ? Json::array()
                : Json::array({{{"uid", "fixture-peer"}, {"display", "Peer"}}});
        Send(handle, request, response);
        if (!behavior_.p2p_early && !behavior_.p2p_solo) {
          RemoteP2p(handle);
        }
      } else if (behavior_.offer_before_join) {
        held_join_ = request;
        server_.send(
            handle,
            protocol::Request(
                "fixture-offer-" + std::to_string(++offers_), "sfu.offer",
                {{"sdp", "fixture-offer-sdp"},
                 {"consumers",
                  protocol::Json::array({{{"mid", "3"},
                                          {"consumer_id", "consumer"},
                                          {"producer_id", "producer"},
                                          {"uid", "peer"},
                                          {"kind", "video"},
                                          {"source", "screen"}}})},
                 {"closed", protocol::Json::array()}}),
            websocketpp::frame::opcode::text);
      } else if (behavior_.hold_join) {
        held_join_ = request;
      } else {
        Json response{
            {"room", {{"room_id", room_}}},
            {"media_mode", behavior_.join_mode},
            {"peers",
             Json::array({{{"uid", "fixture-peer"}, {"display", "Other"}}})}};
        if (behavior_.mode_shape == 1) {
          response.erase("media_mode");
        } else if (behavior_.mode_shape == 2) {
          response["media_mode"] = 17;
        }
        Send(handle, request, response);
        if (behavior_.presence_events) {
          for (const auto& event :
               {protocol::Notification("room.peerJoined",
                                       {{"uid", "temporary"}}),
                protocol::Notification("room.peerLeft", {{"uid", "temporary"}}),
                protocol::Notification(
                    "room.peerJoined",
                    {{"uid", "joined-peer"}, {"display", "New"}})}) {
            server_.send(handle, event, websocketpp::frame::opcode::text);
          }
        }
        if (behavior_.drop_on_join) {
          server_.close(handle, websocketpp::close::status::going_away,
                        "fixture");
        }
      }
    } else if (behavior_.p2p && request.kind == protocol::Kind::kNotification) {
      CHECK(request.data.at("session") == "fixture-p2p");
      if (request.method == "p2p.offer") {
        CHECK(request.data.at("to") == "fixture-peer" &&
              request.data.at("sdp") == "local-offer");
        server_.send(
            handle,
            protocol::Notification("p2p.answer", {{"session", "fixture-p2p"},
                                                  {"from", "fixture-peer"},
                                                  {"sdp", "remote-answer"}}),
            websocketpp::frame::opcode::text);
      } else if (request.method == "p2p.answer") {
        CHECK(request.data.at("sdp") == "local-answer");
      } else if (request.method == "p2p.state") {
        if (request.data.at("state") == "connected") {
          CHECK(request.data.at("path") == "host");
          methods_.push_back("p2p.connected");
          if (behavior_.p2p_switch_sfu)
            server_.send(handle,
                         protocol::Request("p2p-to-sfu", "room.mediaMode",
                                           {{"mode", "sfu"}}),
                         websocketpp::frame::opcode::text);
        }
      } else {
        CHECK(request.method == "p2p.candidate");
        CHECK(request.data.at("to") == "fixture-peer");
        if (request.data.at("candidate") == "") {
          CHECK(!request.data.contains("sdp_mline_index"));
        }
      }
    } else if (request.method == "room.leave") {
      CHECK(request.data.at("room_id") == room_);
      member_ = false;
      // Exercise the real server's notification-before-leave-response ordering.
      server_.send(handle,
                   protocol::Notification("room.closed", {{"reason", "empty"}}),
                   websocketpp::frame::opcode::text);
      if (held_join_) {
        Send(handle, *held_join_, {{"room", {{"room_id", room_}}}});
        held_join_
            .reset();  // A late response from the cancelled RPC generation.
      }
      Send(handle, request, Json::object());
    } else if (request.method == "session.bye") {
      if (!behavior_.hold_bye) {
        member_ = false;
        if constexpr (std::is_same_v<Config, websocketpp::config::asio>) {
          if (behavior_.batch_bye_close) {
            // Put the response and normal close frame in ONE TCP write. The
            // client's native WS can be closing before its posted RPC result
            // runs; this must not turn a successful bye into a network error.
            const std::string response =
                protocol::Success(request.id, Json::object());
            CHECK(response.size() < 126);
            auto wire = std::make_shared<std::string>();
            wire->push_back(static_cast<char>(0x81));
            wire->push_back(static_cast<char>(response.size()));
            wire->append(response);
            wire->append("\x88\x02\x03\xe8", 4);
            auto connection = server_.get_con_from_hdl(handle);
            asio::async_write(
                connection->get_raw_socket(), asio::buffer(*wire),
                [wire, connection](const asio::error_code& error, std::size_t) {
                  CHECK(!error);
                });
            return;
          }
        }
        Send(handle, request, Json::object());
      }
    } else {
      if (request.method == "session.ping" && behavior_.ping_failures) {
        const auto count =
            std::count(methods_.begin(), methods_.end(), "session.ping");
        if (count == 1)
          return;  // Let the production RPC deadline expire.
        if (count != 2) {
          server_.send(handle,
                       protocol::Failure(request.id, count == 4 ? 480 : 504),
                       websocketpp::frame::opcode::text);
          return;
        }
      }
      CHECK(request.method == "session.ping" ||
            request.method == "room.subscribeLevels");
      Send(handle, request, Json::object());
    }
  }

  const Behavior behavior_;
  asio::io_context io_;
  websocketpp::server<Config> server_;
  TlsFixture tls_;
  std::string endpoint_;
  mutable std::mutex mutex_;
  std::vector<std::string> methods_;
  websocketpp::connection_hdl peer_handle_;
  std::optional<protocol::Message> held_join_;
  std::string room_;
  bool member_ = false;
  int offers_ = 0;
  std::thread thread_;
};

template <typename Predicate>
void WaitUntil(Predicate ready, std::chrono::milliseconds timeout = 3s) {
  const auto deadline = Clock::now() + timeout;
  do {
    if (ready()) {
      return;
    }
    std::this_thread::sleep_for(2ms);
  } while (Clock::now() < deadline);
  CHECK(false);
}

app::Submission Submit(eng::SessionEngine& engine,
                       app::SessionCommand command) {
  auto receipt = engine.Submit(std::move(command));
  CHECK(receipt.wait_for(2s) == std::future_status::ready);
  return receipt.get();
}

app::OperationCompleted Finish(eng::SessionEngine& engine,
                               app::OperationId id) {
  CHECK(id != 0);
  std::optional<app::OperationCompleted> result;
  WaitUntil([&engine, id, &result] {
    for (const auto& completed : engine.TakeResults()) {
      CHECK(completed.operation_id == id);
      CHECK(!result);
      result = completed;
    }
    return result.has_value();
  });
  return *result;
}

template <typename Config>
void CheckWorkflow() {
  LoopbackServer<Config> server;
  auto options = server.options();
  auto credentials = std::make_shared<Credentials>(options.endpoint);
  auto engine = eng::SessionEngine::Create(options, credentials);
  CHECK(engine);
  CHECK(Submit(*engine, app::Connect{"wss://other.test/talk/v1/ws"}).error ==
        app::ErrorCode::kConfiguration);
  CHECK(credentials->requests() == 0);
  auto result = Finish(
      *engine, Submit(*engine, app::Connect{options.endpoint}).operation_id);
  CHECK(result.error == app::ErrorCode::kNone);
  CHECK(engine->snapshot().phase == app::SessionPhase::kReady);
  result =
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id);
  CHECK(result.error == app::ErrorCode::kNone && server.retained_member());
  WaitUntil([&server] { return server.Saw("session.ping"); });
  result = Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(result.error == app::ErrorCode::kNone && result.transport_closed);
  CHECK(engine->snapshot().phase == app::SessionPhase::kStopped);
  CHECK(!server.retained_member());
  const auto methods = server.methods();
  const auto leave = std::find(methods.begin(), methods.end(), "room.leave");
  const auto bye = std::find(methods.begin(), methods.end(), "session.bye");
  CHECK(leave != methods.end() && bye != methods.end() && leave < bye);
  engine.reset();
}

void CheckMembersWorkflow() {
  Behavior behavior;
  behavior.presence_events = true;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  WaitUntil([&] {
    return engine->members().ready && engine->members().members.size() == 3;
  });
  const auto snapshot = engine->members();
  CHECK(snapshot.members[0].uid == "fixture-user" &&
        snapshot.members[1].uid == "fixture-peer" &&
        snapshot.members[2].uid == "joined-peer");
  CHECK(Finish(*engine, Submit(*engine, app::LeaveRoom{}).operation_id).error ==
        app::ErrorCode::kNone);
  CHECK(!engine->members().ready && engine->members().members.empty());
  Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
}

void CheckFrontendSession() {
  namespace frontend = rtc_client::frontend;
  auto identity_provider = rtc_client::identity::DevelopmentIdentity::Create();
  CHECK(identity_provider);
  LoopbackServer<websocketpp::config::asio> server;
  auto session = frontend::FrontendSession::Create(*identity_provider);
  CHECK(session);
  char directory[] = "/tmp/rtc-frontend-XXXXXX";
  CHECK(mkdtemp(directory));
  const std::string config = std::string(directory) + "/settings.json";
  const auto encoded = eng::EncodeSettings(
      server.options(), eng::SettingsPolicy::kDevelopmentPlaintext);
  CHECK(encoded);
  {
    std::ofstream stream(config);
    stream << *encoded;
    CHECK(stream.good());
  }
  frontend::StartRequest request{
      config, "fixture-user", "fixture-room", "RK", true, true, {}};
  request.development_auth = false;
  request.manual_credential =
      rtc_client::identity::Credential{"fixture-token", Clock::now() + 60s};
  CHECK(session->Start(request));
  CHECK(!session->Start(request));  // One accepted workflow, no hidden queue.
  WaitUntil([&] {
    return session->snapshot().session.phase ==
           rtc_client::client_gateway::RuntimePhase::kRunning;
  });
  CHECK(server.retained_member());
  CHECK(session->SetOutputGain(0.5, session->snapshot().generation));
  WaitUntil([&] {
    return !session->snapshot().session.gain_pending &&
           session->snapshot().session.gain_error ==
               RTC_CLIENT_ERROR_INVALID_STATE;
  });
  CHECK(session->snapshot().session.phase ==
        rtc_client::client_gateway::RuntimePhase::kRunning);
  CHECK(server.retained_member());  // Control-only backend rejects gain without
                                    // disconnecting.
  session->Stop();
  WaitUntil([&] {
    return session->snapshot().phase == frontend::FrontendPhase::kFinished;
  });
  CHECK(!server.retained_member() &&
        session->snapshot().audio.resources_closed);
  CHECK(session->snapshot().session.transport_closed);
  CHECK(!server.Saw("dev.token"));
  request.development_auth = true;
  request.manual_credential.reset();
  CHECK(session->Start(request));
  WaitUntil([&] {
    return session->snapshot().session.phase ==
           rtc_client::client_gateway::RuntimePhase::kRunning;
  });
  CHECK(session->snapshot().generation == 2);
  session->Close();
  WaitUntil([&] { return session->snapshot().closed; });
  CHECK(!session->Start(request));
  CHECK(!server.retained_member() &&
        session->snapshot().session.transport_closed);
  session.reset();
  CHECK(unlink(config.c_str()) == 0 && rmdir(directory) == 0);
}

template <typename Config = websocketpp::config::asio>
void CheckFrontendRecovery(bool cancel, bool manual_expired = false,
                           bool continuous_failure = false,
                           unsigned short code = 1001,
                           ResumeCase resume = ResumeCase::kExpired,
                           bool notify = false) {
  namespace frontend = rtc_client::frontend;
  namespace gateway = rtc_client::client_gateway;
  auto identity = rtc_client::identity::DevelopmentIdentity::Create();
  CHECK(identity);
  Behavior behavior;
  behavior.resume = resume;
  behavior.drop_on_join = continuous_failure;
  LoopbackServer<Config> server(behavior);
  char directory[] = "/tmp/rtc-recovery-XXXXXX";
  CHECK(mkdtemp(directory));
  const std::string config = std::string(directory) + "/settings.json";
  const auto encoded = eng::EncodeSettings(
      server.options(), eng::SettingsPolicy::kDevelopmentPlaintext);
  CHECK(encoded);
  {
    std::ofstream output(config);
    output << *encoded;
  }
  auto session = frontend::FrontendSession::Create(*identity);
  CHECK(session);
  frontend::StartRequest request{
      config, "fixture-user", "fixture-room", "RK", true, true, {}};
  const auto expiry = Clock::now() + 3s;
  if (manual_expired) {
    request.development_auth = false;
    request.manual_credential =
        rtc_client::identity::Credential{"fixture-token", expiry};
  }
  CHECK(session->Start(request));
  if (!continuous_failure && resume != ResumeCase::kSilentJoin &&
      resume != ResumeCase::kLostJoin && resume != ResumeCase::kNotJoined) {
    WaitUntil([&] {
      return session->snapshot().session.phase ==
             gateway::RuntimePhase::kRunning;
    });
    if (manual_expired)
      while (Clock::now() <= expiry)
        std::this_thread::sleep_for(5ms);
    // Recovery freezes the admitted settings, rather than loading a changed
    // file.
    {
      std::ofstream output(config);
      output << "invalid external replacement";
    }
    server.Disconnect(code, notify);
    if (code == 4001 || code == 4003) {
      WaitUntil([&] {
        return session->snapshot().phase == frontend::FrontendPhase::kFinished;
      });
      CHECK(session->snapshot().session.error ==
            static_cast<unsigned>(code == 4001 ? RTC_CLIENT_ERROR_UNAUTHORIZED
                                               : RTC_CLIENT_ERROR_FORBIDDEN));
      CHECK(server.Count("room.join") == 1 && server.Count("dev.token") == 1);
      session.reset();
      CHECK(unlink(config.c_str()) == 0 && rmdir(directory) == 0);
      return;
    }
  }
  WaitUntil([&] {
    return session->snapshot().phase == frontend::FrontendPhase::kRecovering;
  });
  const auto waiting = session->snapshot();
  CHECK(waiting.audio.resources_closed && !waiting.members.ready &&
        !waiting.video.enabled);
  CHECK(waiting.recovery_attempt == 1);
  if (resume == ResumeCase::kShortTtl) {
    const auto start = Clock::now();
    CHECK(session->RetryNow());
    WaitUntil(
        [&] {
          return session->snapshot().phase ==
                 frontend::FrontendPhase::kFinished;
        },
        3500ms);
    CHECK(Clock::now() - start >= 1500ms);
    CHECK(session->snapshot().recovery_exhausted);
    CHECK(session->snapshot().session.error == RTC_CLIENT_ERROR_TIMEOUT);
    CHECK(server.Count("room.join") == 1 && server.Count("resume") == 1);
  } else if (cancel) {
    session->Stop();
    CHECK(!session->RetryNow());
    WaitUntil([&] {
      return session->snapshot().phase == frontend::FrontendPhase::kFinished;
    });
    CHECK(server.Count("room.join") == 1);
  } else if (manual_expired) {
    CHECK(session->RetryNow());
    WaitUntil([&] {
      return session->snapshot().phase == frontend::FrontendPhase::kFinished;
    });
    CHECK(session->snapshot().credential_required);
    CHECK(session->snapshot().session.error == RTC_CLIENT_ERROR_UNAUTHORIZED);
    CHECK(server.Count("room.join") == 1);
  } else if (resume == ResumeCase::kMissing || resume == ResumeCase::kWrong) {
    CHECK(session->RetryNow());
    WaitUntil([&] {
      return session->snapshot().phase == frontend::FrontendPhase::kFinished;
    });
    CHECK(session->snapshot().session.error == RTC_CLIENT_ERROR_FORBIDDEN);
    CHECK(server.Count("resume") == 1 && server.Count("room.join") == 1);
  } else if (continuous_failure) {
    WaitUntil(
        [&] {
          if (session->snapshot().phase == frontend::FrontendPhase::kRecovering)
            session->RetryNow();
          return session->snapshot().phase ==
                 frontend::FrontendPhase::kFinished;
        },
        10s);
    CHECK(session->snapshot().recovery_exhausted);
    CHECK(server.Count("room.join") == 6 && server.Count("dev.token") == 6);
  } else {
    CHECK(session->RetryNow());
    WaitUntil([&] {
      return session->snapshot().generation == 2 &&
             session->snapshot().session.phase ==
                 gateway::RuntimePhase::kRunning;
    });
    const bool restored = resume == ResumeCase::kMatch ||
                          resume == ResumeCase::kLostJoin ||
                          resume == ResumeCase::kSilentJoin;
    CHECK(!server.Saw("room.leave") && !server.Saw("session.bye"));
    CHECK(server.Count("resume") == 1);
    CHECK(server.Count("room.join") == (restored ? 1u : 2u) &&
          server.Count("dev.token") == 2);
    if (restored)
      CHECK(session->snapshot().members.members.back().uid == "resumed-peer");
    CHECK(session->snapshot().members.ready);
    CHECK(!session->SetOutputGain(
        0.5, 1));  // An old frontend event cannot cross recovery.
  }
  session->Close();
  WaitUntil([&] { return session->snapshot().closed; });
  CHECK(session->snapshot().session.transport_closed);
  session.reset();
  CHECK(unlink(config.c_str()) == 0 && rmdir(directory) == 0);
}

void CheckHeartbeatBudget() {
  Behavior behavior;
  behavior.ping_failures = true;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  const auto options = server.options();
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  WaitUntil(
      [&] { return engine->snapshot().phase == app::SessionPhase::kFailed; },
      11s);
  CHECK(server.Count("session.ping") == 4 && server.Count("room.join") == 1);
  CHECK(engine->snapshot().last_error == app::ErrorCode::kNetwork);
}
void CheckReceiveWorkflow() {
  namespace media = rtc_client::media;
  class Receiver final : public media::AudioReceiver {
   public:
    Receiver(std::atomic<bool>* destroyed, std::atomic<double>* gain)
        : destroyed_(destroyed), gain_(gain) {}
    ~Receiver() override { destroyed_->store(true); }
    media::ReceiveAnswer AnswerWithTracks(
        const std::string& offer,
        const std::vector<media::RemoteTrack>& tracks) override {
      CHECK(tracks.size() == 1 && tracks.front().mid == "3" &&
            tracks.front().uid == "peer" &&
            tracks.front().source == media::RemoteSource::kScreen);
      return Answer(offer);
    }
    media::ReceiveAnswer Answer(const std::string& offer) override {
      CHECK(offer == "fixture-offer-sdp");
      return {media::ReceiveError::kNone, "fixture-answer"};
    }
    media::ReceiveError SetOutputGain(double gain) override {
      gain_->store(gain);
      return media::ReceiveError::kNone;
    }
    media::ReceiveError SetVideoScene(
        const rtc_client::RenderScene& scene) override {
      CHECK(scene.views.size() == 1);
      if (scene.views.front().uid != "peer") {
        return media::ReceiveError::kInvalidArgument;
      }
      scene_revision_ = scene.revision;
      return media::ReceiveError::kNone;
    }
    media::VideoReceiveStatus video_status() override {
      return snapshot().video;
    }
    media::ReceiveSnapshot snapshot() override {
      media::ReceiveSnapshot value;
      value.video.enabled = true;
      value.video.scene_revision = scene_revision_;
      value.capture.error = media::CaptureError::kFormat;
      value.playing = true;
      return value;
    }

   private:
    std::uint64_t scene_revision_ = 0;
    std::atomic<bool>* const destroyed_;
    std::atomic<double>* const gain_;
  };
  Behavior behavior;
  behavior.offer_before_join = true;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  options.audio_receive = media::OutputProfile{"explicit-output", 2, 0.25};
  auto credentials = std::make_shared<Credentials>(options.endpoint);
  CHECK(!eng::SessionEngine::Create(options, credentials));
  std::atomic<bool> destroyed{false};
  std::atomic<double> gain{0.25};
  auto engine = eng::SessionEngine::Create(
      options, credentials,
      [&destroyed, &gain](const media::ReceiverOptions&,
                          media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Receiver>(&destroyed, &gain);
      });
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  CHECK(server.Saw("sfu.answer"));
  WaitUntil([&] { return engine->audio_status().backend.video.enabled; });
  rtc_client::RenderScene scene{
      1, 1, {{1, "3", "producer", "peer", {0, 0, 320, 240}}}};
  CHECK(engine->SetVideoScene(scene));
  CHECK(!engine->SetVideoScene(scene));
  WaitUntil([&] {
    return engine->audio_status().backend.video.completed_revision == 1;
  });
  CHECK(engine->audio_status().backend.video.scene_revision == 1);
  CHECK(engine->audio_status().backend.video.scene_error == 0);
  scene.revision = 2;
  scene.views.front().uid = "wrong-peer";
  CHECK(engine->SetVideoScene(scene));
  WaitUntil([&] {
    return engine->audio_status().backend.video.completed_revision == 2;
  });
  CHECK(engine->audio_status().backend.video.scene_error ==
        static_cast<std::uint32_t>(media::ReceiveError::kInvalidArgument));
  CHECK(engine->audio_status().backend.error == media::ReceiveError::kNone);

  CHECK(Finish(*engine, Submit(*engine, app::SetOutputGain{0.0}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(gain.load() == 0.0 &&
        engine->snapshot().phase == app::SessionPhase::kJoined);
  CHECK(Finish(*engine, Submit(*engine, app::SetOutputGain{1.0}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(gain.load() == 1.0 && server.retained_member());
  CHECK(Submit(*engine, app::SetOutputGain{-0.1}).error ==
        app::ErrorCode::kInvalidArgument);
  CHECK(!destroyed.load());
  CHECK(engine->audio_status().enabled);
  CHECK(engine->audio_status().answers == 1);
  CHECK(!engine->audio_status().resources_closed);
  CHECK(engine->audio_status().backend.playing &&
        engine->audio_status().backend.capture.error ==
            media::CaptureError::kFormat);
  CHECK(Finish(*engine, Submit(*engine, app::LeaveRoom{}).operation_id).error ==
        app::ErrorCode::kNone);
  CHECK(engine->audio_status().resources_closed && destroyed.load());
  CHECK(engine->audio_status().backend.capture.error ==
        media::CaptureError::kFormat);
  destroyed.store(false);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  CHECK(engine->audio_status().generation == 2);
  WaitUntil([&] { return engine->audio_status().backend.video.enabled; });
  scene.generation = 2;
  scene.revision = 1;
  scene.views.front().uid = "peer";
  CHECK(engine->SetVideoScene(scene));
  WaitUntil([&] {
    return engine->audio_status().backend.video.completed_revision == 1;
  });
  CHECK(engine->audio_status().backend.video.scene_error == 0);

  const auto result =
      Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(result.error == app::ErrorCode::kNone && result.transport_closed);
  CHECK(destroyed.load() && !server.retained_member());
}

void CheckReceiveCancellation(bool gain_operation = false) {
  namespace media = rtc_client::media;
  struct State {
    std::atomic<bool> entered{false};
    std::atomic<bool> release{false};
    std::atomic<bool> destroyed{false};
  } state;
  class Receiver final : public media::AudioReceiver {
   public:
    Receiver(State* state, bool gain_operation)
        : state_(state), gain_operation_(gain_operation) {}
    ~Receiver() override { state_->destroyed.store(true); }
    media::ReceiveAnswer Answer(const std::string&) override {
      if (gain_operation_) {
        return {media::ReceiveError::kNone, "fixture-answer"};
      }
      state_->entered.store(true);
      WaitUntil([this] { return state_->release.load(); }, 5s);
      return {media::ReceiveError::kNone, "stale-answer"};
    }
    media::ReceiveError SetOutputGain(double) override {
      if (gain_operation_) {
        state_->entered.store(true);
        WaitUntil([this] { return state_->release.load(); }, 5s);
      }
      return media::ReceiveError::kNone;
    }
    media::ReceiveSnapshot snapshot() override { return {}; }

   private:
    State* const state_;
    const bool gain_operation_;
  };
  Behavior behavior;
  behavior.offer_before_join = true;
  behavior.cancel_answer = !gain_operation;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  options.control.action_timeout = 2s;
  options.control.shutdown_timeout = 3s;
  options.audio_receive = media::OutputProfile{"explicit-output", 2, 0.25};
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint),
      [&state, gain_operation](const media::ReceiverOptions&,
                               media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Receiver>(&state, gain_operation);
      });
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  app::Submission join;
  if (gain_operation) {
    CHECK(Finish(
              *engine,
              Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
              .error == app::ErrorCode::kNone);
    join = Submit(*engine, app::SetOutputGain{0.0});
  } else {
    join = Submit(*engine, app::JoinRoom{"fixture-room", "RK"});
  }
  WaitUntil([&] { return state.entered.load(); });
  const auto shutdown = Submit(*engine, app::Shutdown{});
  if (!gain_operation) {
    WaitUntil([&] { return server.Saw("sfu.cancelled"); });
  }
  CHECK(!state.destroyed.load());
  CHECK(!server.Saw("room.leave"));
  CHECK(!engine->audio_status().resources_closed);
  state.release.store(true);
  bool join_done = false;
  bool shutdown_done = false;
  WaitUntil([&] {
    for (const auto& result : engine->TakeResults()) {
      if (result.operation_id == join.operation_id) {
        CHECK(!join_done && result.error == app::ErrorCode::kCancelled);
        join_done = true;
      } else {
        CHECK(result.operation_id == shutdown.operation_id && !shutdown_done);
        CHECK(result.error == app::ErrorCode::kNone && result.transport_closed);
        shutdown_done = true;
      }
    }
    return join_done && shutdown_done;
  });
  CHECK(state.destroyed.load() && engine->audio_status().resources_closed);
  CHECK(engine->audio_status().answers == (gain_operation ? 1u : 0u));
  CHECK(server.Saw("sfu.answer") == gain_operation);
  CHECK(!server.retained_member());
}

void CheckReceiveHealth(int timeout_count) {
  namespace media = rtc_client::media;
  struct State {
    std::atomic<bool> enabled{false};
    std::atomic<int> inspections{0};
    std::atomic<bool> destroyed{false};
    std::atomic<bool> release{false};
  } state;
  class Receiver final : public media::AudioReceiver {
   public:
    Receiver(State* state, int timeout_count)
        : state_(state), timeout_count_(timeout_count) {}
    ~Receiver() override { state_->destroyed.store(true); }
    media::ReceiveAnswer Answer(const std::string&) override {
      return {media::ReceiveError::kNone, "fixture-answer"};
    }
    media::ReceiveError SetOutputGain(double) override {
      return media::ReceiveError::kNone;
    }
    media::ReceiveSnapshot snapshot() override {
      media::ReceiveSnapshot status;
      if (state_->enabled.load()) {
        const int count = ++state_->inspections;
        if (timeout_count_ < 0) {
          WaitUntil([this] { return state_->release.load(); }, 5s);
          return status;
        }
        status.error = timeout_count_ == 0 ? media::ReceiveError::kDevice
                                           : count <= timeout_count_
                                                 ? media::ReceiveError::kTimeout
                                                 : media::ReceiveError::kNone;
      }
      return status;
    }

   private:
    State* const state_;
    const int timeout_count_;
  };
  Behavior behavior;
  behavior.offer_before_join = true;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  options.audio_receive = media::OutputProfile{"explicit-output", 2, 0.25};
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint),
      [&state, timeout_count](const media::ReceiverOptions&,
                              media::ReceiveError* error) {
        *error = media::ReceiveError::kNone;
        return std::make_unique<Receiver>(&state, timeout_count);
      });
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  state.enabled.store(true);
  if (timeout_count < 0) {
    WaitUntil([&] {
      return engine->audio_status().backend.error ==
             media::ReceiveError::kTimeout;
    });
    CHECK(!state.destroyed.load() && !engine->audio_status().resources_closed);
    state.release.store(true);
  }
  if (timeout_count == 1) {
    WaitUntil(
        [&] {
          return state.inspections.load() >= 2 &&
                 engine->audio_status().backend.error ==
                     media::ReceiveError::kNone;
        },
        4s);
    CHECK(engine->snapshot().phase == app::SessionPhase::kJoined &&
          !state.destroyed.load());
  } else {
    WaitUntil(
        [&] {
          return state.destroyed.load() &&
                 engine->audio_status().resources_closed &&
                 engine->snapshot().phase != app::SessionPhase::kJoined;
        },
        5s);
    CHECK(engine->audio_status().backend.error ==
          (timeout_count == 0 ? media::ReceiveError::kDevice
                              : media::ReceiveError::kTimeout));
    CHECK(engine->snapshot().phase != app::SessionPhase::kJoined);
  }
  if (timeout_count == 0) {
    // Explicit retry after the device becomes usable; never auto-reconnect.
    state.enabled.store(false);
    state.destroyed.store(false);
    CHECK(Finish(*engine,
                 Submit(*engine, app::Connect{options.endpoint}).operation_id)
              .error == app::ErrorCode::kNone);
    CHECK(Finish(
              *engine,
              Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
              .error == app::ErrorCode::kNone);
    CHECK(engine->audio_status().generation == 2);
    CHECK(engine->audio_status().backend.error == media::ReceiveError::kNone);
    CHECK(!engine->audio_status().resources_closed && !state.destroyed.load());
  }
  Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(state.destroyed.load() && engine->audio_status().resources_closed);
}

void CheckReceiveFailure(bool initialization_failure, bool empty_answer) {
  namespace media = rtc_client::media;
  class Receiver final : public media::AudioReceiver {
   public:
    explicit Receiver(bool empty) : empty_(empty) {}
    media::ReceiveAnswer Answer(const std::string&) override {
      return {empty_ ? media::ReceiveError::kNone : media::ReceiveError::kSdp,
              {}};
    }
    media::ReceiveError SetOutputGain(double) override {
      return media::ReceiveError::kNone;
    }
    media::ReceiveSnapshot snapshot() override { return {}; }

   private:
    const bool empty_;
  };
  Behavior behavior;
  behavior.offer_before_join = true;
  behavior.reject_answer = true;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  options.audio_receive = media::OutputProfile{"explicit-output", 2, 0.25};
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint),
      [initialization_failure, empty_answer](
          const media::ReceiverOptions&,
          media::ReceiveError* error) -> std::unique_ptr<media::AudioReceiver> {
        *error = initialization_failure ? media::ReceiveError::kDevice
                                        : media::ReceiveError::kNone;
        if (initialization_failure) {
          return nullptr;
        }
        return std::make_unique<Receiver>(empty_answer);
      });
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error != app::ErrorCode::kNone);
  Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(engine->audio_status().resources_closed);
  CHECK(engine->audio_status().backend.error ==
        (initialization_failure ? media::ReceiveError::kDevice
                                : media::ReceiveError::kSdp));
  CHECK(!server.Saw("sfu.answer"));
  if (initialization_failure) {
    CHECK(!server.Saw("room.join"));
  }
}

void CheckConnectAndJoinCancellation(bool during_join) {
  Behavior behavior;
  behavior.hold_hello = !during_join;
  behavior.hold_join = during_join;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  auto pending = Submit(*engine, app::Connect{options.endpoint});
  if (during_join) {
    CHECK(Finish(*engine, pending.operation_id).error == app::ErrorCode::kNone);
    pending = Submit(*engine, app::JoinRoom{"fixture-room", "RK"});
  }
  WaitUntil([&server, during_join] {
    return server.Saw(during_join ? "room.join" : "session.hello");
  });
  const auto first = engine->Submit(app::Shutdown{});
  const auto repeated = engine->Submit(app::Shutdown{});
  CHECK(first.wait_for(2s) == std::future_status::ready);
  CHECK(repeated.wait_for(2s) == std::future_status::ready);
  CHECK(first.get().operation_id == repeated.get().operation_id);
  std::vector<app::OperationCompleted> results;
  WaitUntil([&engine, &results] {
    auto next = engine->TakeResults();
    results.insert(results.end(), next.begin(), next.end());
    return results.size() == 2;
  });
  CHECK(results[0].operation_id == pending.operation_id);
  CHECK(results[0].error == app::ErrorCode::kCancelled);
  CHECK(results[1].operation_id == first.get().operation_id);
  CHECK(results[1].error == app::ErrorCode::kNone);
  CHECK(results[1].transport_closed);
  CHECK(server.Saw("session.bye"));
  CHECK(!server.retained_member());
}

void CheckFailure(Behavior behavior, app::ErrorCode expected) {
  LoopbackServer<websocketpp::config::asio> server(behavior);
  const auto options = server.options();
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  const auto result = Finish(
      *engine, Submit(*engine, app::Connect{options.endpoint}).operation_id);
  CHECK(result.error == expected);
  CHECK(engine->snapshot().phase == app::SessionPhase::kFailed);
  CHECK(result.transport_closed);
}

void CheckMediaModeContract() {
  for (const std::string mode :
       {"sfu", "p2p", "unknown", "", "missing", "number"}) {
    Behavior behavior;
    behavior.join_mode = mode;
    behavior.mode_shape = mode == "missing" ? 1 : (mode == "number" ? 2 : 0);
    behavior.expect_sfu_policy = true;
    LoopbackServer<websocketpp::config::asio> server(behavior);
    auto options = server.options();
    options.media_preference = app::MediaPreference::kSfu;
    auto engine = eng::SessionEngine::Create(
        options, std::make_shared<Credentials>(options.endpoint));
    CHECK(engine);
    CHECK(Finish(*engine,
                 Submit(*engine, app::Connect{options.endpoint}).operation_id)
              .error == app::ErrorCode::kNone);
    const auto joined = Finish(
        *engine,
        Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id);
    CHECK(joined.error ==
          (mode == "sfu" ? app::ErrorCode::kNone : app::ErrorCode::kProtocol));
    CHECK((engine->snapshot().phase == app::SessionPhase::kJoined) ==
          (mode == "sfu"));
    const auto mode_state = engine->media_mode();
    CHECK(mode_state.preference == app::MediaPreference::kSfu);
    CHECK(mode_state.actual ==
          (mode == "sfu" ? app::MediaMode::kSfu : app::MediaMode::kUnknown));
    CHECK(mode_state.sfu_supported &&
          mode_state.p2p_supported == app::P2pReceiveAvailable());
    CHECK(Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id)
              .transport_closed);
    CHECK(engine->media_mode().actual == app::MediaMode::kUnknown);
    options.media_preference = app::MediaPreference::kP2p;
    CHECK(!eng::SessionEngine::Create(
        options, std::make_shared<Credentials>(options.endpoint)));
  }
}

void CheckP2pRoom(bool offerer, bool early, bool solo, bool conflict,
                  bool video = false) {
  Behavior behavior;
  behavior.p2p = true;
  behavior.p2p_offerer = offerer;
  behavior.p2p_early = early;
  behavior.p2p_solo = solo;
  behavior.p2p_switch_sfu = conflict;
  behavior.p2p_video = video;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  options.audio_receive =
      rtc_client::media::OutputProfile{"explicit-output", 2, 0.25};
  options.media_preference = app::MediaPreference::kP2p;
  if (video) {
    options.video_receive =
        rtc_client::WaylandCanvas{1920, 1080, "/run/wayland-0"};
  }
  auto state = std::make_shared<p2p_fixture::State>();
  state->video = video;
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint),
      [state](const rtc_client::media::ReceiverOptions&,
              rtc_client::media::ReceiveError* error) {
        *error = rtc_client::media::ReceiveError::kNone;
        return std::make_unique<p2p_fixture::Backend>(state);
      });
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  if (solo) {
    CHECK(engine->media_mode().actual == app::MediaMode::kUnknown);
    CHECK(!server.Saw("p2p.offer"));
    server.StartP2p();
  }
  WaitUntil([&] { return server.Saw("p2p.connected"); });
  if (conflict) {
    WaitUntil(
        [&] { return engine->snapshot().phase == app::SessionPhase::kFailed; });
    CHECK(engine->snapshot().last_error == app::ErrorCode::kMediaModeConflict);
    CHECK(server.Saw("p2p.sfu-conflict"));
    CHECK(engine->media_mode().actual == app::MediaMode::kUnknown);
  } else {
    WaitUntil([&] {
      return state->retired == 1 && engine->audio_status().backend.connected;
    });
    CHECK(engine->media_mode().actual == app::MediaMode::kP2p);
    CHECK(state->candidates == 1);
    CHECK(server.Saw(offerer ? "p2p.offer" : "p2p.answer"));
    if (video) {
      WaitUntil([&] {
        return engine->audio_status().backend.video.selected.has_value();
      });
      auto status = engine->audio_status();
      const auto track = *status.backend.video.selected;
      rtc_client::RenderScene scene;
      scene.generation = status.generation;
      scene.revision = 1;
      scene.views = {
          {1, track.mid, track.producer_id, track.uid, {0, 0, 640, 360}}};
      CHECK(engine->SetVideoScene(scene));
      WaitUntil([&] {
        return engine->audio_status().backend.video.completed_revision == 1;
      });
      CHECK(engine->audio_status().backend.video.scene_revision == 1);
      server.UpdateP2pSources(false, false);
      WaitUntil([&] { return !engine->audio_status().backend.video.selected; });
      CHECK(state->updates == 0);
      scene.revision = 2;
      scene.views.clear();
      CHECK(engine->SetVideoScene(scene));
      WaitUntil([&] { return state->updates == 1; });
      CHECK(state->blanks == 1);
      server.UpdateP2pSources(false, true);
      WaitUntil([&] {
        const auto current = engine->audio_status();
        return current.backend.video.selected &&
               current.backend.video.selected->source ==
                   rtc_client::media::RemoteSource::kScreen;
      });
      CHECK(state->updates == 2);
    }
    CHECK(
        Finish(*engine, Submit(*engine, app::LeaveRoom{}).operation_id).error ==
        app::ErrorCode::kNone);
    CHECK(engine->audio_status().resources_closed);
    CHECK(engine->media_mode().actual == app::MediaMode::kUnknown);
  }
  const auto stopped =
      Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(stopped.transport_closed);
  CHECK(state->alive == 0);
}

void CheckAutoCycle(bool offerer, bool sfu_only = false,
                    bool offline_switch = false) {
  Behavior behavior;
  behavior.p2p = behavior.p2p_solo = behavior.auto_cycle = !sfu_only;
  behavior.expect_sfu_policy = behavior.sfu_only_media = sfu_only;
  behavior.resume = ResumeCase::kMatch;
  behavior.lose_first_resume = offline_switch;
  behavior.p2p_offerer = offerer;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  auto options = server.options();
  options.audio_receive =
      rtc_client::media::OutputProfile{"qualified", 2, 0.25};
  options.automatic_media = true;
  options.resume_session = true;
  options.media_preference =
      sfu_only ? app::MediaPreference::kSfu : app::MediaPreference::kAuto;
  auto state = std::make_shared<auto_fixture::State>();
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint),
      [state](const auto&, rtc_client::media::ReceiveError* error) {
        auto context = std::make_unique<rtc_client::media::MediaContext>(
            [state](auto kind, auto* result) {
              *result = rtc_client::media::ReceiveError::kNone;
              return std::make_unique<auto_fixture::Path>(state, kind);
            });
        const auto path =
            context->PreparePath(rtc_client::media::MediaPathKind::kSfu);
        *error = context->SelectPath(path.id);
        return context;
      });
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  CHECK(
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
          .error == app::ErrorCode::kNone);
  CHECK(engine->media_mode().actual == app::MediaMode::kSfu);
  if (sfu_only) {
    for (int i = 0; i < 3; ++i) {
      const auto id = "sfu-subscription-" + std::to_string(i);
      server.Reoffer(id);
      WaitUntil([&] { return server.Saw(id); });
      CHECK(state->pauses == 0 && state->live == 1);
      CHECK(engine->media_mode().actual == app::MediaMode::kSfu &&
            engine->media_mode().phase == 0);
    }
    server.Disconnect();
    WaitUntil(
        [&] { return engine->snapshot().phase == app::SessionPhase::kFailed; });
    CHECK(Finish(*engine,
                 Submit(*engine, app::Connect{options.endpoint}).operation_id)
              .error == app::ErrorCode::kNone);
    CHECK(Finish(
              *engine,
              Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
              .error == app::ErrorCode::kNone);
    CHECK(server.Count("room.join") == 1 && server.Count("resume") == 1);
    CHECK(state->live == 1 && state->next == 1);
    state->network_failure = true;
    WaitUntil([&] { return server.Saw("sfu.restartIce"); });
    state->network_failure = false;
    WaitUntil([&] {
      return server.Saw("ice.answer") &&
             engine->audio_status().backend.connected &&
             engine->audio_status().backend.error ==
                 rtc_client::media::ReceiveError::kNone;
    });
    CHECK(engine->snapshot().phase == app::SessionPhase::kJoined);
    CHECK(server.Count("sfu.restartIce") == 1 &&
          server.Count("room.join") == 1);
    // Successful RPC + SDP exchange alone must not clear a failed ICE state.
    state->network_failure = true;
    WaitUntil(
        [&] { return engine->snapshot().phase == app::SessionPhase::kFailed; });
    CHECK(engine->snapshot().last_error == app::ErrorCode::kNetwork);
    CHECK(server.Count("sfu.restartIce") == 2);
    CHECK(server.Count("ice.answer") == 2);
    CHECK(state->live == 1);
    state->network_failure = false;
    CHECK(Finish(*engine,
                 Submit(*engine, app::Connect{options.endpoint}).operation_id)
              .error == app::ErrorCode::kNone);
    CHECK(Finish(
              *engine,
              Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
              .error == app::ErrorCode::kNone);
    WaitUntil([&] { return engine->audio_status().backend.connected; });
    CHECK(server.Count("room.join") == 1 && server.Count("resume") == 2 &&
          state->next == 1);
  } else {
    server.StartP2p();
    WaitUntil([&] {
      return engine->media_mode().actual == app::MediaMode::kP2p &&
             engine->media_mode().phase == 0;
    });
    CHECK(engine->media_mode().automatic_supported &&
          server.Saw("p2p.connected"));
    if (offline_switch) {
      server.Disconnect();
      WaitUntil([&] {
        return engine->snapshot().phase == app::SessionPhase::kFailed;
      });
      CHECK(Finish(*engine,
                   Submit(*engine, app::Connect{options.endpoint}).operation_id)
                .error == app::ErrorCode::kTimeout);
      CHECK(!server.Saw("session.bye") && state->live > 0);
      CHECK(Finish(*engine,
                   Submit(*engine, app::Connect{options.endpoint}).operation_id)
                .error == app::ErrorCode::kNone);
      CHECK(Finish(*engine, Submit(*engine, app::JoinRoom{"fixture-room", "RK"})
                                .operation_id)
                .error == app::ErrorCode::kNone);
      CHECK(server.Count("room.join") == 1 && server.Count("resume") == 2);
      WaitUntil([&] {
        return engine->media_mode().actual == app::MediaMode::kSfu &&
               engine->media_mode().phase == 0 && server.Saw("auto.sfu-answer");
      });
    } else {
      server.SwitchToSfu();
      WaitUntil([&] { return server.Saw("auto.sfu-ready"); });
    }
    CHECK(server.Saw("auto.sfu-answer"));
    CHECK(engine->media_mode().actual == app::MediaMode::kSfu);
  }
  CHECK(Finish(*engine, Submit(*engine, app::LeaveRoom{}).operation_id).error ==
        app::ErrorCode::kNone);
  CHECK(Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id)
            .transport_closed);
  CHECK(state->live == 0);
}

void CheckDestructorAndAbruptClose() {
  LoopbackServer<websocketpp::config::asio> server;
  const auto options = server.options();
  {
    auto engine = eng::SessionEngine::Create(
        options, std::make_shared<Credentials>(options.endpoint));
    CHECK(engine);
    CHECK(Finish(*engine,
                 Submit(*engine, app::Connect{options.endpoint}).operation_id)
              .error == app::ErrorCode::kNone);
    CHECK(Finish(
              *engine,
              Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id)
              .error == app::ErrorCode::kNone);
    // Destruction, not a test-side manual leave, must drive the same
    // transaction.
  }
  CHECK(server.Saw("room.leave") && server.Saw("session.bye"));
  CHECK(!server.retained_member());

  Behavior behavior;
  behavior.drop_on_join = true;
  LoopbackServer<websocketpp::config::asio> abrupt(behavior);
  const auto abrupt_options = abrupt.options();
  auto engine = eng::SessionEngine::Create(
      abrupt_options, std::make_shared<Credentials>(abrupt_options.endpoint));
  CHECK(engine);
  CHECK(Finish(
            *engine,
            Submit(*engine, app::Connect{abrupt_options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  const auto join = Submit(*engine, app::JoinRoom{"fixture-room", "RK"});
  WaitUntil([&engine] {
    return engine->snapshot().phase == app::SessionPhase::kFailed;
  });
  const auto results = engine->TakeResults();
  CHECK(results.size() == 1 && results[0].operation_id == join.operation_id);
  CHECK(engine->snapshot().transport_closed);
}

void CheckMissingByeAndConcurrentSubmit() {
  Behavior behavior;
  behavior.hold_bye = true;
  LoopbackServer<websocketpp::config::asio> hanging(behavior);
  auto options = hanging.options();
  options.control.action_timeout = 100ms;
  options.control.shutdown_timeout = 250ms;
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  const auto started = Clock::now();
  const auto result =
      Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(result.error == app::ErrorCode::kTimeout);
  CHECK(!result.transport_closed);
  CHECK(engine->snapshot().phase == app::SessionPhase::kFailed);
  engine.reset();
  CHECK(Clock::now() - started < 2s);

  LoopbackServer<websocketpp::config::asio> server;
  options = server.options();
  options.command_capacity = 4;
  options.control.result_capacity = 2;
  engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  std::mutex mutex;
  std::vector<std::shared_future<app::Submission>> receipts;
  std::vector<std::thread> callers;
  for (int index = 0; index < 4; ++index) {
    callers.emplace_back([&engine, &options, &mutex, &receipts] {
      for (int item = 0; item < 20; ++item) {
        auto receipt = engine->Submit(app::Connect{options.endpoint});
        std::lock_guard<std::mutex> lock(mutex);
        receipts.push_back(std::move(receipt));
      }
    });
  }
  for (auto& caller : callers) {
    caller.join();
  }
  receipts.push_back(engine->Submit(app::Shutdown{}));
  std::set<app::OperationId> accepted;
  for (auto& receipt : receipts) {
    CHECK(receipt.wait_for(3s) == std::future_status::ready);
    if (receipt.get().operation_id != 0) {
      CHECK(accepted.insert(receipt.get().operation_id).second);
    }
  }
  WaitUntil([&engine] {
    return engine->snapshot().phase == app::SessionPhase::kStopped;
  });
  const auto results = engine->TakeResults();
  CHECK(results.size() == accepted.size());
  for (const auto& completed : results) {
    CHECK(accepted.erase(completed.operation_id) == 1);
  }
  CHECK(accepted.empty());
}

void CheckTlsAndResultBackpressure() {
  LoopbackServer<websocketpp::config::asio_tls> secure;
  auto options = secure.options();
  options.ca_file
      .clear();  // An untrusted test CA must never become verify-off.
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kTls);
  engine.reset();

  LoopbackServer<websocketpp::config::asio> server;
  options = server.options();
  options.development_allow_ws = false;
  CHECK(!eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint)));
  options.development_allow_ws = true;
  options.control.result_capacity = 1;
  engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Submit(*engine, app::Connect{options.endpoint}).operation_id != 0);
  WaitUntil([&engine] {
    return engine->snapshot().phase == app::SessionPhase::kReady;
  });
  // The controller has published its result, but the caller hasn't consumed it.
  CHECK(Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).error ==
        app::ErrorCode::kCapacity);
  CHECK(Submit(*engine, app::Shutdown{}).operation_id != 0);
  WaitUntil([&engine] {
    return engine->snapshot().phase == app::SessionPhase::kStopped;
  });
  CHECK(engine->TakeResults().size() == 2);

  Behavior behavior;
  behavior.reject_join = true;
  LoopbackServer<websocketpp::config::asio> forbidden(behavior);
  options = forbidden.options();
  engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  const auto result =
      Finish(*engine,
             Submit(*engine, app::JoinRoom{"fixture-room", "RK"}).operation_id);
  CHECK(result.error == app::ErrorCode::kForbidden);
  CHECK(result.transport_closed);
}

void CheckBatchedByeClose() {
  Behavior behavior;
  behavior.batch_bye_close = true;
  LoopbackServer<websocketpp::config::asio> server(behavior);
  const auto options = server.options();
  auto engine = eng::SessionEngine::Create(
      options, std::make_shared<Credentials>(options.endpoint));
  CHECK(engine);
  CHECK(Finish(*engine,
               Submit(*engine, app::Connect{options.endpoint}).operation_id)
            .error == app::ErrorCode::kNone);
  const auto result =
      Finish(*engine, Submit(*engine, app::Shutdown{}).operation_id);
  CHECK(result.error == app::ErrorCode::kNone);
  CHECK(result.transport_closed);
}

rtc_client_v1* ApiClient(const eng::SessionEngineOptions& options,
                         std::size_t capacity = 64) {
  const auto settings =
      Json{{"schema_version", 1},        {"endpoint", options.endpoint},
           {"ca_file", options.ca_file}, {"result_capacity", capacity},
           {"action_timeout_ms", 500},   {"shutdown_timeout_ms", 1200}}
          .dump();
  rtc_client_options_v1 config{};
  config.struct_size = sizeof(config);
  config.abi_version = RTC_CLIENT_ABI_V1;
  config.settings_json = {settings.data(),
                          static_cast<std::uint32_t>(settings.size())};
  rtc_client_v1* client = nullptr;
  CHECK(rtc_client_v1_create(&config, &client) == RTC_CLIENT_OK);
  CHECK(rtc_client_v1_replace_token(client, {"fixture-token", 13}, 60000) ==
        RTC_CLIENT_OK);
  return client;
}

rtc_client_submission_v1 ApiSubmit(rtc_client_v1* client, std::uint32_t kind) {
  rtc_client_command_v1 command{};
  command.struct_size = sizeof(command);
  command.abi_version = RTC_CLIENT_ABI_V1;
  command.kind = kind;
  if (kind == RTC_CLIENT_JOIN) {
    command.room_id = {"fixture-room", 12};
    command.display = {"RK", 2};
  }
  std::uint64_t request = 0;
  CHECK(rtc_client_v1_submit(client, &command, &request) == RTC_CLIENT_OK);
  rtc_client_submission_v1 receipt{};
  receipt.struct_size = sizeof(receipt);
  receipt.abi_version = RTC_CLIENT_ABI_V1;
  WaitUntil([&] {
    const auto status =
        rtc_client_v1_poll_submission(client, request, &receipt);
    CHECK(status == RTC_CLIENT_OK || status == RTC_CLIENT_PENDING);
    return status == RTC_CLIENT_OK;
  });
  return receipt;
}

rtc_client_result_v1 ApiFinish(rtc_client_v1* client, std::uint64_t operation) {
  CHECK(operation != 0);
  rtc_client_result_v1 result{};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  WaitUntil([&] {
    const auto status = rtc_client_v1_poll_result(client, &result);
    CHECK(status == RTC_CLIENT_OK || status == RTC_CLIENT_EMPTY);
    return status == RTC_CLIENT_OK;
  });
  CHECK(result.operation_id == operation);
  CHECK(result.error == RTC_CLIENT_ERROR_NONE);
  return result;
}

void CheckPublicApi() {
  LoopbackServer<websocketpp::config::asio_tls> server;
  auto* client = ApiClient(server.options(), 1);
  const auto connected = ApiSubmit(client, RTC_CLIENT_CONNECT);
  rtc_client_snapshot_v1 snapshot{};
  snapshot.struct_size = sizeof(snapshot);
  snapshot.abi_version = RTC_CLIENT_ABI_V1;
  WaitUntil([&] {
    CHECK(rtc_client_v1_snapshot(client, &snapshot) == RTC_CLIENT_OK);
    return snapshot.phase == RTC_CLIENT_READY;
  });
  CHECK(ApiSubmit(client, RTC_CLIENT_JOIN).error == RTC_CLIENT_ERROR_CAPACITY);
  ApiFinish(client, connected.operation_id);
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_JOIN).operation_id);
  CHECK(server.retained_member());
  CHECK(rtc_client_v1_snapshot(client, &snapshot) == RTC_CLIENT_OK);
  CHECK(snapshot.room_size == 12 &&
        std::string(snapshot.room_id) == "fixture-room");
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_LEAVE).operation_id);
  CHECK(!server.retained_member());
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_JOIN).operation_id);
  const auto stopped =
      ApiFinish(client, ApiSubmit(client, RTC_CLIENT_SHUTDOWN).operation_id);
  CHECK(stopped.transport_closed == 1);
  CHECK(server.Saw("room.leave") && server.Saw("session.bye"));
  CHECK(!server.retained_member());
  CHECK(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK && !client);

  // Destruction while joined uses the same real leave/bye cleanup.
  LoopbackServer<websocketpp::config::asio_tls> destructor;
  client = ApiClient(destructor.options());
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_CONNECT).operation_id);
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_JOIN).operation_id);
  CHECK(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
  CHECK(destructor.Saw("room.leave") && destructor.Saw("session.bye"));
  CHECK(!destructor.retained_member());
}

void CheckApiResultCacheAndCancellation() {
  Behavior behavior;
  behavior.hold_join = true;
  LoopbackServer<websocketpp::config::asio_tls> server(behavior);
  auto* client = ApiClient(server.options());
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_CONNECT).operation_id);
  const auto joining = ApiSubmit(client, RTC_CLIENT_JOIN);
  WaitUntil([&] { return server.Saw("room.join"); });
  const auto stopping = ApiSubmit(client, RTC_CLIENT_SHUTDOWN);
  rtc_client_snapshot_v1 snapshot{};
  snapshot.struct_size = sizeof(snapshot);
  snapshot.abi_version = RTC_CLIENT_ABI_V1;
  WaitUntil([&] {
    CHECK(rtc_client_v1_snapshot(client, &snapshot) == RTC_CLIENT_OK);
    return snapshot.phase == RTC_CLIENT_STOPPED;
  });
  rtc_client_result_v1 result{};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  CHECK(rtc_client_v1_poll_result(client, &result) == RTC_CLIENT_OK);
  CHECK(result.operation_id == joining.operation_id);
  CHECK(result.error == RTC_CLIENT_ERROR_CANCELLED);
  rtc_client_command_v1 command{};
  command.struct_size = sizeof(command);
  command.abi_version = RTC_CLIENT_ABI_V1;
  command.kind = RTC_CLIENT_CONNECT;
  std::uint64_t request = 0;
  CHECK(rtc_client_v1_submit(client, &command, &request) ==
        RTC_CLIENT_CAPACITY);
  CHECK(request == 0);
  ApiFinish(client, stopping.operation_id);
  CHECK(ApiSubmit(client, RTC_CLIENT_CONNECT).error ==
        RTC_CLIENT_ERROR_STOPPED);
  CHECK(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
}

void CheckApiConcurrentReceipts() {
  LoopbackServer<websocketpp::config::asio_tls> server;
  auto* client = ApiClient(server.options());
  std::vector<std::thread> callers;
  for (int index = 0; index < 4; ++index) {
    callers.emplace_back([client] {
      for (int iteration = 0; iteration < 50; ++iteration) {
        const auto receipt = ApiSubmit(client, RTC_CLIENT_LEAVE);
        CHECK(receipt.operation_id == 0);
        CHECK(receipt.error == RTC_CLIENT_ERROR_INVALID_STATE);
        CHECK(rtc_client_v1_safety_mute(client) == RTC_CLIENT_OK);
        rtc_client_snapshot_v1 snapshot{};
        snapshot.struct_size = sizeof(snapshot);
        snapshot.abi_version = RTC_CLIENT_ABI_V1;
        CHECK(rtc_client_v1_snapshot(client, &snapshot) == RTC_CLIENT_OK);
        CHECK(snapshot.phase == RTC_CLIENT_IDLE);
      }
    });
  }
  for (auto& caller : callers) {
    caller.join();
  }
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_SHUTDOWN).operation_id);
  CHECK(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
}

void SignalChild(const char* endpoint, const char* ca_file) {
  // First action before starting Engine threads: inherited blocked signals.
  auto signals = rtc_client::platform::TerminationSource::Create();
  CHECK(signals && signals->native_handle() >= 0);
  CHECK(!rtc_client::platform::TerminationSource::Create());
  CHECK(signals->Poll() == rtc_client::platform::TerminationState::kNone);
  eng::SessionEngineOptions options;
  options.endpoint = endpoint;
  options.ca_file = ca_file;
  auto* client = ApiClient(options);
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_CONNECT).operation_id);
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_JOIN).operation_id);
  std::cout << "ready\n" << std::flush;
  pollfd descriptor{signals->native_handle(), POLLIN, 0};
  CHECK(poll(&descriptor, 1, 5000) == 1);
  CHECK(signals->Poll() == rtc_client::platform::TerminationState::kRequested);
  CHECK(signals->Poll() == rtc_client::platform::TerminationState::kRequested);
  CHECK(rtc_client_v1_safety_mute(client) == RTC_CLIENT_OK);
  ApiFinish(client, ApiSubmit(client, RTC_CLIENT_SHUTDOWN).operation_id);
  CHECK(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
  // Engine workers have stopped before the source restores the original mask.
  signals.reset();
}

void CheckRealSignalExit(int signal) {
  LoopbackServer<websocketpp::config::asio_tls> server;
  auto options = server.options();
  int ready[2];
  CHECK(pipe2(ready, O_CLOEXEC) == 0);
  char program[] = "/proc/self/exe";
  char mode[] = "--termination-child";
  char* arguments[] = {program, mode, options.endpoint.data(),
                       options.ca_file.data(), nullptr};
  const pid_t child = fork();
  CHECK(child >= 0);
  if (child == 0) {
    // Only async-signal-safe operations between multithreaded fork and exec.
    close(ready[0]);
    if (dup2(ready[1], STDOUT_FILENO) < 0) {
      _exit(126);
    }
    close(ready[1]);
    execv(program, arguments);
    _exit(127);
  }
  close(ready[1]);
  pollfd descriptor{ready[0], POLLIN, 0};
  const int readable = poll(&descriptor, 1, 5000);
  char message[32]{};
  const auto bytes =
      readable == 1 ? read(ready[0], message, sizeof(message)) : 0;
  const bool joined = bytes == 6 && std::string(message, 6) == "ready\n";
  if (!joined) {
    close(ready[0]);
    kill(child, SIGKILL);  // Only this test's explicitly created child.
    waitpid(child, nullptr, 0);
    CHECK(joined);
  }
  CHECK(kill(child, signal) == 0);
  int status = 0;
  pid_t finished = 0;
  const auto deadline = Clock::now() + 5s;
  do {
    finished = waitpid(child, &status, WNOHANG);
    if (finished != 0) {
      break;
    }
    std::this_thread::sleep_for(2ms);
  } while (Clock::now() < deadline);
  if (finished == 0) {
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
  }
  close(ready[0]);
  CHECK(finished == child);
  CHECK(WIFEXITED(status) && WEXITSTATUS(status) == 0);
  CHECK(server.Saw("room.leave") && server.Saw("session.bye"));
  CHECK(!server.retained_member());
}

void CheckDevelopmentIdentity() {
  auto provider = rtc_client::identity::DevelopmentIdentity::Create();
  CHECK(provider);
  CHECK(!rtc_client::identity::DevelopmentIdentity::Create());
  const auto never_cancelled = [] { return false; };
  {
    LoopbackServer<websocketpp::config::asio_tls> server;
    const auto options = server.options();
    const auto result =
        provider->Fetch(options.endpoint, options.ca_file, "fixture-user",
                        "fixture-room", false, never_cancelled);
    CHECK(result.credential && result.credential->token == "fixture-token");
    CHECK(result.credential->expires_at > Clock::now());
    CHECK(provider
              ->Fetch(options.endpoint, "", "fixture-user", "fixture-room",
                      false, never_cancelled)
              .error == rtc_client::identity::IdentityError::kTls);
  }
  for (const int status : {200, 302, 401}) {
    Behavior behavior;
    behavior.identity_status = status;
    LoopbackServer<websocketpp::config::asio> server(behavior);
    const auto endpoint = server.options().endpoint;
    CHECK(!provider
               ->Fetch(endpoint, "", "fixture-user", "fixture-room", false,
                       never_cancelled)
               .credential);
    const auto result = provider->Fetch(endpoint, "", "fixture-user",
                                        "fixture-room", true, never_cancelled);
    CHECK(result.credential.has_value() == (status == 200));
    if (status != 200) {
      CHECK(result.error == rtc_client::identity::IdentityError::kHttp);
    }
    CHECK(provider
              ->Fetch(endpoint, "", "fixture-user", "fixture-room", true,
                      [] { return true; })
              .error == rtc_client::identity::IdentityError::kCancelled);
  }
  for (const bool oversized : {false, true}) {
    Behavior behavior;
    behavior.identity_invalid = !oversized;
    behavior.identity_large = oversized;
    LoopbackServer<websocketpp::config::asio> server(behavior);
    CHECK(!provider
               ->Fetch(server.options().endpoint, "", "fixture-user",
                       "fixture-room", true, never_cancelled)
               .credential);
  }
}

void CheckSessionRuntime() {
  namespace gateway = rtc_client::client_gateway;
  LoopbackServer<websocketpp::config::asio_tls> server;
  const auto options = server.options();
  const auto settings = Json{
      {"schema_version", 1},
      {"endpoint", options.endpoint},
      {"ca_file",
       options.ca_file}}.dump();
  auto runtime =
      gateway::SessionRuntime::Create(settings, "fixture-room", "RK", false);
  CHECK(runtime);
  CHECK(runtime->Start({"fixture-token", Clock::now() + 60s}));
  WaitUntil([&] {
    runtime->Tick();
    return runtime->status().phase == gateway::RuntimePhase::kRunning;
  });
  runtime->RequestStop();
  runtime->RequestStop();
  WaitUntil([&] {
    runtime->Tick();
    return runtime->finished();
  });
  CHECK(runtime->status().phase == gateway::RuntimePhase::kStopped);
  CHECK(runtime->status().transport_closed && !server.retained_member());
  CHECK(server.Saw("room.leave") && server.Saw("session.bye"));
}

void CheckRuntimeEdges() {
  namespace gateway = rtc_client::client_gateway;
  for (const int scenario : {0, 1, 2, 3}) {
    Behavior behavior;
    behavior.hold_join = scenario == 1;
    behavior.reject_join = scenario == 2;
    behavior.drop_on_join = scenario == 3;
    LoopbackServer<websocketpp::config::asio> server(behavior);
    const auto settings = Json{
        {"schema_version", 1},
        {"endpoint", server.options().endpoint},
        {"action_timeout_ms", 500},
        {"shutdown_timeout_ms",
         1200}}.dump();
    auto runtime =
        gateway::SessionRuntime::Create(settings, "fixture-room", "RK", true);
    CHECK(runtime && runtime->Start({"fixture-token", Clock::now() + 60s}));
    if (scenario == 0) {
      runtime->RequestStop();  // Before consuming Connect's receipt.
    } else if (scenario == 1) {
      WaitUntil([&] {
        runtime->Tick();
        return server.Saw("room.join");
      });
      runtime->RequestStop();  // Candidate membership must still be cleaned.
    }
    WaitUntil([&] {
      runtime->Tick();
      return runtime->finished();
    });
    CHECK(runtime->status().transport_closed);
    if (scenario <= 1) {
      CHECK(runtime->status().phase == gateway::RuntimePhase::kStopped);
      CHECK(!server.retained_member());
    } else {
      CHECK(runtime->status().phase == gateway::RuntimePhase::kFailed);
      CHECK(runtime->status().error != RTC_CLIENT_ERROR_NONE);
    }
  }
  LoopbackServer<websocketpp::config::asio> server;
  const auto settings =
      Json{{"schema_version", 1}, {"endpoint", server.options().endpoint}}
          .dump();
  auto runtime =
      gateway::SessionRuntime::Create(settings, "fixture-room", "RK", true);
  CHECK(runtime);
  CHECK(!runtime->Start({"fixture-token", Clock::now() - 1ms}));
  CHECK(runtime->status().phase == gateway::RuntimePhase::kIdle);
  const auto expiry = Clock::now() + 3s;
  CHECK(runtime->Start({"fixture-token", expiry}));
  WaitUntil([&] {
    runtime->Tick();
    return runtime->status().phase == gateway::RuntimePhase::kRunning;
  });
  // Cross the credential boundary on a real authenticated socket. The old
  // implementation sent room.leave/session.bye here and failed this check.
  const auto observe_until = expiry + 250ms;
  while (Clock::now() < observe_until) {
    runtime->Tick();
    CHECK(runtime->status().phase == gateway::RuntimePhase::kRunning);
    CHECK(runtime->status().error == RTC_CLIENT_ERROR_NONE);
    CHECK(server.retained_member());
    CHECK(!server.Saw("room.leave") && !server.Saw("session.bye"));
    std::this_thread::sleep_for(5ms);
  }
  auto second =
      gateway::SessionRuntime::Create(settings, "fixture-room", "RK", true);
  CHECK(second && !second->Start({"fixture-token", expiry}));
  CHECK(second->status().phase == gateway::RuntimePhase::kIdle);
  runtime->RequestStop();
  WaitUntil([&] {
    runtime->Tick();
    return runtime->finished();
  });
  CHECK(runtime->status().phase == gateway::RuntimePhase::kStopped);
  CHECK(runtime->status().error == RTC_CLIENT_ERROR_NONE);
  CHECK(runtime->status().transport_closed && !server.retained_member());
  CHECK(server.Saw("room.leave") && server.Saw("session.bye"));
}

template <typename Config>
void CheckApplicationProcess(int signal, bool rejected = false) {
  Behavior behavior;
  behavior.identity_status = rejected ? 302 : 200;
  LoopbackServer<Config> server(behavior);
  const auto options = server.options();
  char pattern[] = "/tmp/rtc-application-test-XXXXXX";
  CHECK(mkdtemp(pattern));
  const std::string directory = pattern;
  const std::string config = directory + "/client.json";
  const std::string log = directory + "/client.log";
  {
    std::ofstream stream(config);
    stream << Json{{"schema_version", 1},
                   {"endpoint", options.endpoint},
                   {"ca_file", options.ca_file}}
                  .dump();
  }
  char executable[4096]{};
  const auto size =
      readlink("/proc/self/exe", executable, sizeof(executable) - 1);
  CHECK(size > 0 && size < static_cast<ssize_t>(sizeof(executable) - 1));
  std::string program(executable, static_cast<std::size_t>(size));
  program = program.substr(0, program.find_last_of('/') + 1) + "rtc-talk";
  std::vector<std::string> values{
      program,  "--config",     config,  "--uid", "fixture-user",
      "--room", "fixture-room", "--log", log,     "--development-auth"};
  if (options.development_allow_ws) {
    values.push_back("--allow-insecure-development");
  }
  std::vector<char*> arguments;
  for (auto& value : values) {
    arguments.push_back(value.data());
  }
  arguments.push_back(nullptr);
  int output[2];
  CHECK(pipe2(output, O_CLOEXEC) == 0);
  const pid_t child = fork();
  CHECK(child >= 0);
  if (child == 0) {
    close(output[0]);
    if (dup2(output[1], STDOUT_FILENO) < 0) {
      _exit(126);
    }
    close(output[1]);
    execv(program.c_str(), arguments.data());
    _exit(127);
  }
  close(output[1]);
  std::string text;
  bool signalled = false;
  const auto deadline = Clock::now() + 8s;
  while (Clock::now() < deadline) {
    pollfd descriptor{output[0], POLLIN, 0};
    if (poll(&descriptor, 1, 50) <= 0) {
      continue;
    }
    char buffer[1024];
    const auto count = read(output[0], buffer, sizeof(buffer));
    if (count <= 0) {
      break;
    }
    text.append(buffer, static_cast<std::size_t>(count));
    CHECK(text.size() <= 32768);
    if (!signalled && !rejected &&
        text.find("state=joined ") != std::string::npos) {
      CHECK(kill(child, signal) == 0);
      signalled = true;
    }
  }
  close(output[0]);
  int status = 0;
  pid_t finished = waitpid(child, &status, WNOHANG);
  const auto exit_deadline = Clock::now() + 3s;
  while (finished == 0 && Clock::now() < exit_deadline) {
    std::this_thread::sleep_for(2ms);
    finished = waitpid(child, &status, WNOHANG);
  }
  if (finished == 0) {
    kill(child, SIGKILL);
    waitpid(child, nullptr, 0);
  }
  CHECK(finished == child && WIFEXITED(status));
  CHECK(WEXITSTATUS(status) == (rejected ? 4 : 0));
  CHECK(text.find("fixture-token") == std::string::npos);
  CHECK(server.Saw("dev.token"));
  if (!rejected) {
    CHECK(signalled);
    CHECK(text.find("state=stopped error=0 cleanup=0 transport_closed=1") !=
          std::string::npos);
    CHECK(server.Saw("room.leave") && server.Saw("session.bye"));
    CHECK(!server.retained_member());
  } else {
    CHECK(!server.Saw("session.hello"));
  }
  std::ifstream stream(log);
  const std::string records((std::istreambuf_iterator<char>(stream)),
                            std::istreambuf_iterator<char>());
  CHECK(records.find("fixture-token") == std::string::npos);
  stream.close();
  CHECK(unlink(config.c_str()) == 0);
  CHECK(unlink(log.c_str()) == 0);
  CHECK(rmdir(directory.c_str()) == 0);
}
}  // namespace

int main(int argc, char** argv) {
  if (argc == 4 && std::string(argv[1]) == "--termination-child") {
    return TestMain([&] { SignalChild(argv[2], argv[3]); });
  }
  if (argc == 2 && std::string(argv[1]) == "--application-tests") {
    return TestMain([] {
      CheckHeartbeatBudget();
      CheckFrontendSession();
      for (auto scenario :
           {ResumeCase::kShortTtl, ResumeCase::kMatch, ResumeCase::kMissing,
            ResumeCase::kWrong, ResumeCase::kLostJoin, ResumeCase::kSilentJoin,
            ResumeCase::kNotJoined})
        CheckFrontendRecovery(false, false, false, 1001, scenario);
      CheckFrontendRecovery(false, false, false, 4001);
      CheckFrontendRecovery(false, false, false, 4003);
      for (const auto code : {4001, 4003})
        CheckFrontendRecovery(false, false, false, code, ResumeCase::kExpired,
                              true);
      CheckFrontendRecovery(false);
      CheckFrontendRecovery<websocketpp::config::asio_tls>(false);
      CheckFrontendRecovery(true);
      CheckFrontendRecovery(false, true);
      CheckFrontendRecovery(false, false, true);
      CheckAutoCycle(false, true);
      CheckAutoCycle(false, false, true);
      CheckDevelopmentIdentity();
      CheckSessionRuntime();
      CheckRuntimeEdges();
      CheckApplicationProcess<websocketpp::config::asio>(SIGTERM);
      CheckApplicationProcess<websocketpp::config::asio_tls>(SIGINT);
      CheckApplicationProcess<websocketpp::config::asio>(SIGTERM, true);
    });
  }
  return TestMain([] {
    CheckAutoCycle(true);
    CheckAutoCycle(false);
    CheckP2pRoom(false, true, false, false);
    CheckP2pRoom(true, false, false, false);
    CheckP2pRoom(true, false, true, false);
    CheckP2pRoom(false, false, false, true);
    CheckP2pRoom(true, false, false, false, true);
    CheckP2pRoom(false, true, false, false, true);
    CheckMediaModeContract();
    CheckReceiveWorkflow();
    CheckMembersWorkflow();
    CheckReceiveCancellation();
    CheckReceiveCancellation(true);
    CheckReceiveHealth(0);
    CheckReceiveHealth(1);
    CheckReceiveHealth(3);
    CheckReceiveHealth(-1);
    CheckReceiveFailure(true, false);
    CheckReceiveFailure(false, false);
    CheckReceiveFailure(false, true);
    CheckWorkflow<websocketpp::config::asio>();
    CheckWorkflow<websocketpp::config::asio_tls>();
    CheckConnectAndJoinCancellation(false);
    CheckConnectAndJoinCancellation(true);
    Behavior rejected;
    rejected.reject_auth = true;
    CheckFailure(rejected, app::ErrorCode::kUnauthorized);
    Behavior malformed;
    malformed.invalid_hello = true;
    CheckFailure(malformed, app::ErrorCode::kProtocol);
    CheckDestructorAndAbruptClose();
    CheckMissingByeAndConcurrentSubmit();
    CheckTlsAndResultBackpressure();
    CheckBatchedByeClose();
    CheckPublicApi();
    CheckApiResultCacheAndCancellation();
    CheckApiConcurrentReceipts();
    CheckRealSignalExit(SIGTERM);
    CheckRealSignalExit(SIGINT);
  });
}
