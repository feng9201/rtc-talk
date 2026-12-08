// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file rpc_test.cpp
 * @brief Regression tests for rpc behavior.
 */

#include "rtc_client/signaling/rpc.h"

#include <chrono>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include "protocol_test_support.h"
#include "test.h"
using rtc_client::RpcPeer;
using rtc_client::RpcResult;
using rtc_client::ServerRequest;
using rtc_client::protocol::Json;
using rtc_client::protocol::Message;
using rtc_client::protocol::Notification;
using rtc_client::protocol::Request;
using rtc_client::protocol::Success;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;
int main() {
  return TestMain([] {
    const RpcPeer::Time now{};
    std::vector<Message> wire;
    bool can_send = true;
    RpcPeer rpc(
        [&](const std::string& text) {
          wire.push_back(DecodeChecked(text));
          return can_send;
        },
        2);
    CHECK(rpc.Begin(
                 "bad method", Json::object(), [](RpcResult) {}, now)
              .empty());
    CHECK(rpc.pending() == 0);
    int calls = 0, code = 0, handled = 0, notifications = 0;
    bool bad_callback = false;
    std::optional<ServerRequest> incoming;
    rpc.SetHandlers(
        [&](const ServerRequest& r) {
          ++handled;
          incoming = r;
        },
        [&](const Message&) { ++notifications; });
    auto id = rpc.Begin(
        "session.ping", Json::object(),
        [&](RpcResult r) {
          ++calls;
          bad_callback |= !r.ok;
        },
        now);
    CHECK(!id.empty() && rpc.pending() == 1);
    // The server's ID intentionally equals a client ID: namespaces are
    // separate.
    rpc.Receive(DecodeChecked(Request(id, "sfu.offer", {{"sdp", "v=0"}})), now);
    CHECK(incoming && handled == 1 && rpc.pending() == 1);
    rpc.Receive(DecodeChecked(Request(id, "sfu.offer", {{"sdp", "v=0"}})), now);
    CHECK(handled == 1);
    rpc.Receive(DecodeChecked(Success(id, Json::object())), now);
    CHECK(calls == 1 && rpc.pending() == 0);
    rpc.Receive(DecodeChecked(Success(id, Json::object())), now);
    CHECK(calls == 1);
    CHECK(rpc.Respond(*incoming, {true, 0, {{"sdp", "answer"}}}, now));
    CHECK(!rpc.Respond(*incoming, {true, 0, Json::object()}, now));
    rpc.Receive(DecodeChecked(Request(id, "sfu.offer", {{"sdp", "v=0"}})), now);
    CHECK(handled == 1 && wire.back().ok &&
          wire.back().data["sdp"] == "answer");
    rpc.Receive(
        DecodeChecked(Notification("room.peerLeft", {{"uid", "other"}})), now);
    CHECK(notifications == 1);
    auto one = rpc.Begin(
        "room.join", Json::object(),
        [&](RpcResult r) {
          ++calls;
          code = r.code;
        },
        now);
    auto two = rpc.Begin(
        "sfu.publish", Json::object(),
        [&](RpcResult r) {
          ++calls;
          code = r.code;
        },
        now, 15s);
    CHECK(!one.empty() && !two.empty());
    CHECK(rpc.Begin(
                 "session.ping", Json::object(), [](RpcResult) {}, now)
              .empty());
    rpc.Tick(now + 10s);
    CHECK(calls == 2 && code == 504 && rpc.pending() == 1);
    rpc.Receive(DecodeChecked(Success(two, Json::object())), now + 15s);
    CHECK(calls == 3 && code == 504);
    can_send = false;
    CHECK(!rpc.Begin(
                  "session.ping", Json::object(),
                  [&](RpcResult r) {
                    ++calls;
                    bad_callback |= r.code != 480;
                  },
                  now)
               .empty());
    CHECK(calls == 4 && rpc.pending() == 0);
    can_send = true;
    auto pending = rpc.Begin(
        "room.join", Json::object(),
        [&](RpcResult r) {
          ++calls;
          bad_callback |= r.code != 487;
        },
        now);
    CHECK(!pending.empty());
    rpc.Receive(DecodeChecked(Request("s-2", "sfu.offer", Json::object())),
                now);
    const auto stale = *incoming;
    rpc.Reset(2);
    CHECK(calls == 5 && rpc.pending() == 0);
    CHECK(!rpc.Respond(stale, {true, 0, Json::object()}, now));
    rpc.Receive(DecodeChecked(Success(pending, Json::object())), now);
    CHECK(calls == 5);

    rpc.SetHandlers({}, {});
    rpc.Receive(DecodeChecked(Request("s-3", "future.method", Json::object())),
                now);
    CHECK(wire.back().error_code == 501);
    rpc.SetHandlers([&](const ServerRequest& r) { incoming = r; }, {});
    rpc.Receive(DecodeChecked(Request("s-4", "sfu.offer", Json::object())),
                now);
    CHECK(rpc.Respond(*incoming, {true, 0, Json::object()}, now + 15s));
    CHECK(wire.back().error_code == 504);
    rpc.Receive(DecodeChecked(Request("s-5", "sfu.offer", Json::object())),
                now);
    rpc.Tick(now + 15s);
    CHECK(wire.back().id == "s-5" && wire.back().error_code == 504);
    CHECK(!rpc.Respond(*incoming, {true, 0, Json::object()}, now));

    // A close invoked by a cancellation callback must win over outer reset.
    CHECK(!rpc.Begin(
                  "session.ping", Json::object(),
                  [&](RpcResult) { rpc.Close(); }, now)
               .empty());
    rpc.Reset(3);
    CHECK(rpc.Begin(
                 "session.ping", Json::object(), [](RpcResult) {}, now)
              .empty());
    rpc.Reset(4);
    CHECK(!rpc.Begin(
                  "session.ping", Json::object(),
                  [](RpcResult) { throw std::runtime_error("test"); }, now)
               .empty());
    rpc.Close();  // callback exceptions never escape.
    CHECK(rpc.pending() == 0);
    CHECK(!bad_callback);
  });
}
