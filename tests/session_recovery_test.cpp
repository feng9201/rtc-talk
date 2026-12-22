#include "rtcwin/client_gateway/c_abi_engine_client.h"
#include "rtcwin/signaling/protocol.h"

#include <websocketpp/config/asio_no_tls.hpp>
#include <websocketpp/server.hpp>

#include <QApplication>
#include <QEventLoop>
#include <QTimer>

#include <iostream>

namespace {
using namespace rtcwin;
using namespace signaling;
using Server = websocketpp::server<websocketpp::config::asio>;

enum class Scenario {
  JoinBeforeAdmission, JoinResponseLost, Resume, MissingRoom, WrongRoom,
  Rejoin, RejoinDenied, Dissolve, LastLeave, Heartbeat, Deadline, FloorHeld
};

bool Run(Scenario scenario, bool silent_ping = false) {
  Server server;
  server.clear_access_channels(websocketpp::log::alevel::all);
  server.clear_error_channels(websocketpp::log::elevel::all);
  server.init_asio();
  server.set_validate_handler([&](websocketpp::connection_hdl handle) {
    server.get_con_from_hdl(handle)->select_subprotocol("talk.v1.json");
    return true;
  });
  server.listen(asio::ip::tcp::endpoint(asio::ip::address_v4::loopback(), 0));
  websocketpp::lib::error_code ec;
  const auto port = server.get_local_endpoint(ec).port();
  if (ec) return false;
  const bool initial = scenario == Scenario::JoinBeforeAdmission ||
                       scenario == Scenario::JoinResponseLost;
  const bool expired = scenario == Scenario::Rejoin || scenario == Scenario::RejoinDenied;
  const bool heartbeat = scenario == Scenario::Heartbeat;
  const bool deadline = scenario == Scenario::Deadline;
  const bool lost = deadline || scenario == Scenario::MissingRoom || scenario == Scenario::WrongRoom ||
                    scenario == Scenario::RejoinDenied;
  const bool closing = scenario == Scenario::Dissolve || scenario == Scenario::LastLeave;
  int hellos = 0, joins = 0, joined = 0, left = 0, errors = 0;
  int pings = 0, warnings = 0, restored = 0;
  bool had_media = false;
  bool requested_resume = false, reconnecting = false, finished = false;
  domain::SessionSnapshot state;
  websocketpp::connection_hdl current;
  Json view = {{"room", {{"room_id", "test"}, {"role", "host"}}},
                     {"media_mode", "sfu"}};
  if (closing) {
    view["media_mode"] = "p2p";
    view["p2p"] = {{"session", "test-p2p"}, {"peer", "B"}, {"role", "answerer"}};
  }
  const auto send = [&](const Json& message) {
    server.send(current, message.dump(), websocketpp::frame::opcode::text, ec);
  };
  const auto close_room = [&] {
    send({{"v", 1}, {"type", "ntf"}, {"method", "room.closed"},
          {"data", {{"reason", "hangup"}}}});
  };
  server.set_message_handler([&](websocketpp::connection_hdl handle, Server::message_ptr msg) {
    current = handle;
    const Json request = ParseMessage(msg->get_payload());
    if (request.value("type", "") != "req") return;
    const auto id = request.at("id").get<std::string>();
    const auto method = request.value("method", "");
    if (method == "session.hello") {
      Json hello = {{"session_id", "original"}};
      if (heartbeat) hello["heartbeat_interval"] = 1;
      if (deadline) hello["resume_ttl"] = 2;
      if (scenario == Scenario::Resume) hello["resume_ttl"] = "invalid";
      if (++hellos == 2) {
        requested_resume = request["data"].value("resume", Json::object())
                               .value("session_id", "") == "original";
        if (deadline) return;  // Keep the retry socket open without a hello reply.
        hello["resumed"] = !expired;
        if (expired) hello["session_id"] = "new";
        if (!expired && scenario != Scenario::MissingRoom &&
            scenario != Scenario::JoinBeforeAdmission) {
          hello["room"] = view;
          if (scenario == Scenario::FloorHeld) {
            hello["server_time"] = 100000;
            hello["room"]["room"]["policy"] = {{"talk_mode", "ptt"}};
            hello["room"]["floor"] = {{"holder", "A"}, {"expires_at", 115000}};
          }
          if (scenario == Scenario::WrongRoom) hello["room"]["room"]["room_id"] = "other";
        }
      }
      send(Response(id, hello));
    } else if (method == "session.ping" && heartbeat) {
      ++pings;
      // Exercise the real ten-second request timers on demand, while keeping
      // the default regression fast. Only one ping may be outstanding.
      if (silent_ping && pings > 2) return;
      if (pings == 2) send(Response(id, Json::object()));
      else send(Failure(id, 504, "timeout"));
    } else if (method == "room.join") {
      if (++joins == 1 && initial) {
        server.close(handle, websocketpp::close::status::going_away, "offline", ec);
      } else if (joins == 2 && scenario == Scenario::RejoinDenied) {
        send(Failure(id, 403, "denied"));
      } else {
        Json data = view;
        if (!initial && joins == 1) data["room"]["role"] = "member";
        send(Response(id, data));
      }
    } else {
      if (method == "room.leave") close_room();
      send(Response(id, Json::object()));
    }
  });
  server.start_accept();
  QEventLoop loop;
  QTimer pump;
  QObject::connect(&pump, &QTimer::timeout, &loop, [&] { server.poll(); });
  pump.start(5);
  client_gateway::CAbiEngineClient client;
  const auto finish = [&] {
    if (finished) return;
    finished = true;
    QTimer::singleShot(120, &loop, &QEventLoop::quit);
  };
  QObject::connect(&client, &application::EngineClient::SnapshotChanged, &loop,
      [&](const domain::SessionSnapshot& snapshot) {
        state = snapshot;
        had_media |= state.media_enabled;
        if (state.connection == domain::ConnectionPhase::Reconnecting) reconnecting = true;
        if (reconnecting && state.connection == domain::ConnectionPhase::Ready &&
            domain::IsHost(state)) finish();
      });
  QObject::connect(&client, &application::EngineClient::Joined, &loop, [&] {
    if (++joined != 1 || initial) return;
    if (scenario == Scenario::Dissolve) close_room();
    else if (scenario == Scenario::LastLeave) client.LeaveRoom();
    else if (!heartbeat) client.ForceReconnect();
  });
  QObject::connect(&client, &application::EngineClient::Left, &loop, [&] {
    ++left;
    finish();
  });
  QObject::connect(&client, &application::EngineClient::ErrorOccurred, &loop,
      [&](const domain::AppError& error) {
        if (error.operation == "session.resume") ++errors;
      });
  QObject::connect(&client, &application::EngineClient::Notice, &loop,
      [&](const QString& message, const QString&) {
        if (message.contains(QStringLiteral("网络异常"))) ++warnings;
        if (message == QStringLiteral("信令连接已恢复")) ++restored;
      });
  domain::PrejoinOptions options;
  options.signaling_url = "ws://127.0.0.1:" + std::to_string(port);
  options.user_id = "A";
  options.room_id = "test";
  options.token = "test";
  options.audio_backend = closing ? domain::AudioBackend::Fake : domain::AudioBackend::None;
  client.ConnectAndJoin(options);
  QTimer::singleShot(silent_ping ? 32000 : heartbeat ? 8000 : 4500, &loop, &QEventLoop::quit);
  loop.exec();
  const bool exited = lost || closing;
  const bool ok = finished && (!closing || had_media) && !ec && joined == 1 && left == int(exited) &&
      (!heartbeat || (pings == 4 && warnings == 2 && restored == 1)) &&
      (scenario != Scenario::FloorHeld || (state.floor.self_has_floor &&
          state.floor.expires_in_ms > 0 && state.floor.expires_in_ms <= 15000)) &&
      errors == int(lost) && hellos == (closing ? 1 : 2) &&
      (closing || (requested_resume && reconnecting)) &&
      joins == (expired || scenario == Scenario::JoinBeforeAdmission ? 2 : 1) &&
      (exited ? state.join == domain::JoinPhase::NotJoined && state.room_id.empty()
              : domain::CanUseRoomControls(state) && state.room_id == "test" &&
                    domain::IsHost(state) && state.mic_muted && !state.camera_on && !state.sharing);
  if (!ok) std::cerr << "scenario=" << int(scenario) << " hello=" << hellos
                     << " joins=" << joins << " joined=" << joined << " left=" << left
                     << " errors=" << errors << " finished=" << finished << " " << ec.message() << '\n';
  return ok;
}
}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  if (app.arguments().contains(QStringLiteral("--silent-ping")))
    return Run(Scenario::Heartbeat, true) ? 0 : 1;
  for (auto scenario : {Scenario::JoinBeforeAdmission, Scenario::JoinResponseLost,
                        Scenario::Resume, Scenario::MissingRoom, Scenario::WrongRoom,
                        Scenario::Rejoin, Scenario::RejoinDenied, Scenario::Dissolve,
                        Scenario::LastLeave, Scenario::Heartbeat, Scenario::Deadline,
                        Scenario::FloorHeld}) {
    if (!Run(scenario)) return 1;
  }
  return 0;
}
