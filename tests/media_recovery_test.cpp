#include "rtcwin/client_api.h"
#include "rtcwin/signaling/protocol.h"
#include "rtcwin/webrtc_media/media_session.h"

#include <websocketpp/config/asio_no_tls.hpp>
#include <websocketpp/server.hpp>

#include <atomic>
#include <chrono>
#include <iostream>
#include <memory>
#include <thread>

int main() {
  using namespace rtcwin;
  using namespace signaling;
  using namespace std::chrono_literals;
  using Server = websocketpp::server<websocketpp::config::asio>;

  webrtc_media::MediaSession remote;
  webrtc_media::MediaConfig config;
  config.audio_backend = "fake";
  webrtc_media::MediaError error;
  webrtc_media::MediaSfuOffer tracks;
  std::string early_offer;
  if (!remote.Initialize(config, {}, {}, &error) ||
      !remote.CreateSfuPublishOffer(&tracks, &error) ||
      !remote.CreateP2pOffer(true, &early_offer, &error)) return 1;

  struct Events {
    std::atomic<int> ready{0}, resumed{0}, published{0}, sfu{0}, errors{0};
    std::atomic<int> muted{-1};
  } events;
  rtcwin_options options{};
  options.struct_size = sizeof(options);
  options.abi_version = RTCWIN_ABI_VERSION;
  options.userdata = &events;
  options.on_event = [](void* opaque, const char* name, const char* body) {
    auto& e = *static_cast<Events*>(opaque);
    const std::string method(name);
    if (method == "media.stats") {
      // Engine replies have numeric IDs, unlike WebSocket signaling packets.
      const auto response = Json::parse(body, nullptr, false);
      if (!response.is_object() || !response.value("ok", false) ||
          !response.contains("data") || !response["data"].contains("muted") ||
          !response["data"]["muted"].is_boolean()) {
        ++e.errors;
        return;
      }
      e.muted = response["data"]["muted"].get<bool>() ? 1 : 0;
    }
    if (method == "session.ready") ++e.ready;
    if (method == "session.resumed") ++e.resumed;
    if (method == "media.published") ++e.published;
    if (method == "room.mediaMode" && ParseMessage(body)["data"].value("mode", "") == "sfu")
      ++e.sfu;
    if (method == "media.error") {
      ++e.errors;
      std::cerr << body << '\n';
    }
  };

  Server server;
  server.clear_access_channels(websocketpp::log::alevel::all);
  server.clear_error_channels(websocketpp::log::elevel::all);
  server.init_asio();
  server.set_validate_handler([&](websocketpp::connection_hdl h) {
    server.get_con_from_hdl(h)->select_subprotocol("talk.v1.json");
    return true;
  });
  server.listen(asio::ip::tcp::endpoint(asio::ip::address_v4::loopback(), 0));
  websocketpp::lib::error_code ec;
  const auto port = server.get_local_endpoint(ec).port();
  if (ec) return 1;
  websocketpp::connection_hdl current;
  const auto send = [&](const Json& msg) {
    server.send(current, msg.dump(), websocketpp::frame::opcode::text, ec);
  };
  const auto notify = [&](const char* method, Json data) {
    send({{"v", 1}, {"type", "ntf"}, {"method", method}, {"data", data}});
  };
  int hellos = 0, joins = 0, publishes = 0, offers = 0, subscriptions = 0;
  int answers = 0;
  bool failed = false;
  Json view = {{"room", {{"room_id", "room"}}}, {"media_mode", "p2p"},
               {"peers", Json::array({{{"uid", "B"}}})}, {"p2p_video", true},
               {"p2p", {{"session", "old"}, {"peer", "B"}, {"role", "answerer"}}}};
  server.set_message_handler([&](websocketpp::connection_hdl h, Server::message_ptr msg) {
    current = h;
    const Json req = ParseMessage(msg->get_payload());
    const auto id = req.value("id", "");
    const auto method = req.value("method", "");
    const Json data = req.value("data", Json::object());
    if (method == "session.hello") {
      Json hello = {{"session_id", "local"}};
      if (++hellos > 1) {
        hello["server_time"] = 100000;
        hello["resumed"] = true;
        hello["room"] = view;
      }
      send(Response(id, hello));
    } else if (method == "room.join") {
      ++joins;
      notify("p2p.offer", {{"session", "old"}, {"from", "B"}, {"sdp", early_offer}});
      send(Response(id, view));
    } else if (method == "p2p.answer") {
      if (data.value("session", "") != "old" ||
          !remote.ApplyP2pAnswer(data.value("sdp", ""), &error)) failed = true;
      ++answers;
    } else if (method == "sfu.publish") {
      ++publishes;
      std::string answer;
      if (!remote.CreateSfuSubscribeAnswer(data.at("sdp").get<std::string>(),
                                           {}, &answer, &error)) failed = true;
      send(Response(id, {{"sdp", answer}}));
    } else if (method == "sfu.restartIce" && data.value("pc", "") == "recv") {
      send(Response(id, Json::object()));
      send(MakeRequest("sub", "sfu.offer", {{"sdp", tracks.sdp},
          {"consumers", Json::array({{{"uid", "B"}, {"mid", tracks.camera_mid},
                                      {"kind", "video"}, {"source", "camera"}}})}}));
    } else if (id == "sub") {
      if (!req.value("ok", false) || !remote.ApplySfuPublishAnswer(
              data.value("sdp", ""), &error)) failed = true;
      ++subscriptions;
    } else if (method == "p2p.offer") {
      if (data.value("session", "") != "new" || data.value("to", "") != "B" ||
          data.value("sdp", "").find("m=video") == std::string::npos) failed = true;
      ++offers;
    } else if (req.value("type", "") == "req") {
      send(Response(id, Json::object()));
    }
  });
  server.start_accept();
  std::unique_ptr<rtcwin_handle, decltype(&rtcwin_destroy)> client(
      rtcwin_create(&options), rtcwin_destroy);
  const auto wait = [&](const char* step, auto predicate) {
    const auto deadline = std::chrono::steady_clock::now() + 4s;
    while (!failed && !ec && !events.errors && std::chrono::steady_clock::now() < deadline) {
      server.poll();
      if (predicate() && !failed && !ec && !events.errors) return true;
      std::this_thread::sleep_for(5ms);
    }
    std::cerr << step << " failed " << error.message << " " << ec.message()
              << " published=" << publishes << " subscriptions=" << subscriptions
              << " offers=" << offers << " resumed=" << events.resumed << '\n';
    return false;
  };
  const auto reconnect = [&] {
    return rtcwin_submit(client.get(), "session.forceReconnect", "{}", 5000);
  };
  const std::string join = Json{{"url", "ws://127.0.0.1:" + std::to_string(port)},
      {"user_id", "A"}, {"room_id", "room"}, {"token", "local"},
      {"audio_backend", "fake"}}.dump();
  if (!client || !rtcwin_submit(client.get(), "session.connectAndJoin", join.c_str(), 5000) ||
      !wait("initial P2P", [&] { return events.ready == 1 && answers == 1; })) return 1;

  const auto check_mute = [&](bool expected) {
    events.muted = -1;
    return rtcwin_submit(client.get(), "media.stats", "{}", 5000) &&
           wait("actual microphone mute", [&] { return events.muted == int(expected); });
  };
  view["room"]["policy"] = {{"talk_mode", "ptt"}};
  view["floor"] = {{"holder", "A"}, {"expires_at", 115000}};
  view["media_mode"] = "sfu";
  view.erase("p2p");
  if (!reconnect() || !wait("resume SFU", [&] {
        return events.resumed == 1 && events.published == 1 && subscriptions == 1;
      })) return 1;
  if (!check_mute(false)) return 1;
  view["room"]["policy"]["talk_mode"] = "moderated";
  view["floor"]["holder"] = "B";
  if (!reconnect() || !wait("keep negotiated SFU", [&] {
        return events.resumed == 2;
      })) return 1;
  if (!check_mute(true)) return 1;
  view["floor"] = {{"holder", "A"}, {"expires_at", 99999}};
  if (!reconnect() || !wait("expired floor", [&] { return events.resumed == 3; }) ||
      !check_mute(true)) return 1;
  view["room"]["policy"]["talk_mode"] = "free";
  view["floor"] = {{"holder", nullptr}};
  view["media_mode"] = "p2p";
  view["p2p"] = {{"session", "new"}, {"peer", "B"}, {"role", "offerer"}};
  if (!reconnect() || !wait("resume P2P", [&] {
        return events.resumed == 4 && offers == 1;
      })) return 1;

  notify("p2p.close", {{"session", "old"}});
  notify("p2p.offer", {{"session", "old"}, {"from", "B"}, {"sdp", "invalid"}});
  notify("p2p.answer", {{"session", "new"}, {"from", "wrong"}, {"sdp", "invalid"}});
  notify("p2p.candidate", {{"session", "old"}, {"from", "B"}, {"candidate", "invalid"}});
  const auto until = std::chrono::steady_clock::now() + 200ms;
  if (!wait("stale events", [&] { return std::chrono::steady_clock::now() >= until; }) ||
      events.sfu != 0) return 1;
  notify("p2p.close", {{"session", "new"}});
  notify("p2p.close", {{"session", "new"}});
  if (!wait("peer left", [&] { return events.sfu == 1; })) return 1;
  notify("p2p.offer", {{"session", "new"}, {"from", "B"}, {"sdp", "invalid"}});
  const auto settled = std::chrono::steady_clock::now() + 150ms;
  if (!wait("closed session", [&] { return std::chrono::steady_clock::now() >= settled; })) return 1;
  return joins == 1 && publishes == 1 && subscriptions == 1 &&
         events.sfu == 1 && events.errors == 0 ? 0 : 1;
}
