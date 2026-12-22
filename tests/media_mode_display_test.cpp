#include "rtcwin/client_gateway/c_abi_engine_client.h"
#include "rtcwin/signaling/protocol.h"
#include "rtcwin/ui/pages/room_page.h"
#include "rtcwin/ui/pages/prejoin_page.h"
#include "rtcwin/ui/theme/theme.h"
#include "rtcwin/ui/widgets/pill.h"

#include <websocketpp/config/asio_no_tls.hpp>
#include <websocketpp/server.hpp>

#include <QApplication>
#include <QEventLoop>
#include <QLabel>
#include <QTimer>

#include <atomic>
#include <iostream>
#include <thread>

int main(int argc, char** argv) {
  using namespace rtcwin;
  using namespace signaling;
  using Server = websocketpp::server<websocketpp::config::asio>;
  QApplication app(argc, argv);
  app.setApplicationVersion(QStringLiteral("1.2.3.4"));
  ui::theme::Apply(app);
  ui::RoomPage room;
  ui::PrejoinPage prejoin;
  int failures = 0;
  const auto check = [&](bool ok, const char* message) {
    if (ok) return;
    ++failures;
    std::cerr << message << '\n';
  };
  for (auto* page : {static_cast<QWidget*>(&room), static_cast<QWidget*>(&prejoin)}) {
    auto* version = page->findChild<QLabel*>(QStringLiteral("AppVersion"));
    check(version && version->text() == QStringLiteral("v1.2.3.4"),
          "header must use the application version");
  }
  auto* badge = room.findChild<ui::Pill*>(QStringLiteral("MediaMode"));
  check(badge != nullptr, "room mode badge missing");
  if (!badge) return 1;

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
  if (ec) return 1;
  std::atomic<bool> requested_p2p{false};
  std::atomic<int> scenario{0};
  std::atomic<int> leaves{0};
  std::atomic<bool> unexpected_sfu{false};
  bool reconnect_hello = false;
  const auto send = [&](websocketpp::connection_hdl handle, const Json& message) {
    server.send(handle, message.dump(), websocketpp::frame::opcode::text);
  };
  server.set_message_handler([&](websocketpp::connection_hdl handle, Server::message_ptr message) {
    const auto request = ParseMessage(message->get_payload());
    const auto id = request.value("id", std::string{});
    const auto method = request.value("method", std::string{});
    if (method == "session.hello") {
      if (scenario == 8 && reconnect_hello) {
        send(handle, Response(id,
            {{"session_id", "mode-test"}, {"resumed", true},
             {"room", {{"room", {{"room_id", "test"}}}, {"media_mode", "sfu"}}}}));
      } else {
        if (scenario == 8) reconnect_hello = true;
        send(handle, Response(id, {{"session_id", "mode-test"}}));
      }
    } else if (method == "room.join") {
      requested_p2p = request["data"]["policy"]["media_mode"] == "p2p";
      const int test_case = scenario.load();
      const bool p2p_room = test_case == 1 || test_case == 3 ||
                            (test_case >= 5 && test_case <= 8) || test_case == 10;
      Json joined = {{"media_mode", p2p_room ? "p2p" : "sfu"}};
      if (test_case == 1 || test_case == 5 || test_case == 6 || test_case == 8 || test_case == 10) {
        joined["p2p"] = {{"session", "test-p2p"}, {"peer", "B"}, {"role", "answerer"}};
      }
      if (test_case == 9) {
        joined["room"] = {{"role", "host"}, {"policy", {{"media_mode", "p2p"}}}};
      }
      send(handle, Response(id, joined));
      if (test_case == 0) {
        server.set_timer(150, [&, handle](const websocketpp::lib::error_code& error) {
          if (error) return;
          send(handle, MakeRequest("to-p2p", "room.mediaMode",
              {{"media_mode", "p2p"}, {"p2p",
                  {{"session", "test-p2p"}, {"peer", "B"}, {"role", "answerer"}}}}));
        });
      } else if (test_case == 2) {
        server.set_timer(150, [&, handle](const websocketpp::lib::error_code& error) {
          if (error) return;
          send(handle, {{"v", 1}, {"type", "ntf"}, {"method", "session.resumed"},
              {"data", {{"room", {{"room", {{"room_id", "test"}}},
                                   {"media_mode", "p2p"}}}}}});
        });
      } else if (test_case == 10) {
        server.set_timer(150, [&, handle](const websocketpp::lib::error_code& error) {
          if (!error) send(handle, {{"v", 1}, {"type", "ntf"}, {"method", "p2p.close"},
                                    {"data", {{"session", "test-p2p"}}}});
        });
      } else if (test_case == 5 || test_case == 6) {
        server.set_timer(150, [&, handle, test_case](const websocketpp::lib::error_code& error) {
          if (error) return;
          if (test_case == 5) {
            send(handle, MakeRequest("forbidden-sfu", "room.mediaMode", {{"mode", "sfu"}}));
          } else {
            send(handle, {{"v", 1}, {"type", "ntf"}, {"method", "room.mediaMode"},
                          {"data", {{"mode", "sfu"}}}});
          }
        });
      }
    } else if (id == "to-p2p" && request.value("ok", false)) {
      send(handle, {{"v", 1}, {"type", "ntf"}, {"method", "room.mediaMode"},
                    {"data", {{"media_mode", "sfu"}}}});
    } else if (request.value("type", "") == "req") {
      if (method == "room.leave") ++leaves;
      if (scenario >= 4 && method == "sfu.publish") unexpected_sfu = true;
      send(handle, Response(id, Json::object()));
    }
  });
  server.start_accept();
  std::thread listener([&] { server.run(); });
  for (int test_case = 0; test_case < 11; ++test_case) {
    scenario = test_case;
    leaves = 0;
    client_gateway::CAbiEngineClient client;
    domain::PrejoinOptions options;
    options.signaling_url = "ws://127.0.0.1:" + std::to_string(port);
    options.user_id = "A";
    options.room_id = "test";
    options.token = "test";
    options.media_mode = test_case == 1 || test_case >= 4
                             ? domain::MediaModePreference::P2p
                             : domain::MediaModePreference::Auto;
    options.audio_backend = domain::AudioBackend::Fake;
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, &QEventLoop::quit);
    bool saw_p2p = false;
    bool done = false;
    bool rejected = false;
    bool reconnect_scheduled = false;
    const bool expect_rejection = test_case == 4 || test_case == 5 ||
                                  test_case == 6 || test_case == 8 || test_case == 9 ||
                                  test_case == 10;
    QObject::connect(&client, &application::EngineClient::ErrorOccurred,
        &loop, [&](const domain::AppError& error) {
          if (error.code == 409 && error.message.find("强制 P2P") != std::string::npos) {
            rejected = true;
          }
        });
    QTimer cleanup;
    QObject::connect(&cleanup, &QTimer::timeout, &loop, [&] {
      if (expect_rejection && rejected && leaves > 0) {
        done = true;
        loop.quit();
      }
    });
    cleanup.start(10);
    QObject::connect(&client, &application::EngineClient::SnapshotChanged,
        &loop, [&](const domain::SessionSnapshot& state) {
          room.SetState(state);
          if (state.media_mode.empty()) return;
          if (test_case >= 4) {
            check(state.media_mode != "sfu", "forced P2P exposed an SFU room");
          }
          check(badge->text() == QString::fromStdString(state.media_mode).toUpper(),
                "badge disagrees with the current mode");
          if (state.media_mode == "p2p") saw_p2p = true;
          if (test_case == 8 && saw_p2p && !reconnect_scheduled) {
            reconnect_scheduled = true;
            QTimer::singleShot(150, &client, [&client] { client.ForceReconnect(); });
          }
          if (expect_rejection) return;
          done = test_case == 0 ? saw_p2p && state.media_mode == "sfu"
                               : test_case == 3 ? state.media_mode == "sfu" : saw_p2p;
          if (done) loop.quit();
        });
    client.ConnectAndJoin(options);
    timeout.start(4000);
    loop.exec();
    if (!done) std::cerr << "scenario=" << test_case << '\n';
    check(done, "mode did not reach the expected state");
    check(!expect_rejection || rejected, "forced mode mismatch did not report an error");
  }
  server.stop();
  listener.join();
  check(requested_p2p, "forced P2P was not sent to the server");
  check(!unexpected_sfu, "forced P2P attempted to publish through SFU");
  std::cout << (failures ? "media mode display: FAIL\n" : "media mode display: PASS\n");
  return failures ? 1 : 0;
}
