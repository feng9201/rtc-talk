// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file protocol_test.cpp
 * @brief Regression tests for protocol behavior.
 */

#include <string>
#include <vector>

#include "protocol_test_support.h"
#include "rtc_client/protocol/message.h"
#include "test.h"
using rtc_client::protocol::Decode;
using rtc_client::protocol::Failure;
using rtc_client::protocol::Json;
using rtc_client::protocol::Kind;
using rtc_client::protocol::kMaxMessageBytes;
using rtc_client::protocol::Notification;
using rtc_client::protocol::Request;
using rtc_client::protocol::Success;
int main() {
  return TestMain([] {
    auto req =
        DecodeChecked(Request("c-1", "room.join", {{"room_id", "rk-client"}}));
    CHECK(req.kind == Kind::kRequest && req.id == "c-1" &&
          req.method == "room.join");
    CHECK(req.data["room_id"] == "rk-client");
    auto res = DecodeChecked(Success("s-1", {{"sdp", "v=0"}}));
    CHECK(res.kind == Kind::kResponse && res.ok && res.data["sdp"] == "v=0");
    CHECK(DecodeChecked(Failure("s-2", 501)).error_code == 501);
    CHECK(
        DecodeChecked(Notification("session.kicked", {{"reason", "replaced"}}))
            .kind == Kind::kNotification);
    CHECK(DecodeChecked(
              R"({"v":1,"type":"ntf","method":"room.peerLeft","future":true})")
              .data.empty());
    const std::vector<std::string> bad = {
        "",
        "{",
        "[]",
        "null",
        "true",
        R"({"v":1.0,"type":"req"})",
        R"({"v":2,"type":"ntf","method":"room.closed"})",
        R"({"v":1,"type":"unknown"})",
        R"({"v":1,"type":"req","method":"x"})",
        R"({"v":1,"type":"req","id":"","method":"x"})",
        R"({"v":1,"type":"req","id":1,"method":"x"})",
        R"({"v":1,"type":"req","id":"c\n1","method":"x"})",
        R"({"v":1,"type":"ntf","method":"a b"})",
        R"({"v":1,"type":"ntf","method":"room.x","data":[]})",
        R"({"v":1,"type":"res","id":"c-1","ok":1})",
        R"({"v":1,"type":"res","id":"c-1","ok":false})",
        R"({"v":1,"type":"res","id":"c-1","ok":false,"error":{"code":"403"}})",
        R"({"v":1,"type":"res","id":"c-1","ok":false,)"
        R"("error":{"code":9999999999999999999}})",
        std::string(kMaxMessageBytes + 1, 'x'),
        std::string(40, '[') + "0" + std::string(40, ']')};
    for (const auto& text : bad) {
      CHECK(!Decode(text));
    }
    CHECK(Request("c-1", "bad method", Json::object()).empty());
    CHECK(
        Success("c-1", {{"huge", std::string(kMaxMessageBytes, 'x')}}).empty());
    CHECK(Decode(R"({"v":1,"type":"ntf","method":"room.x",)"
                 R"("data":{"text":"[\\\"{}]"}})"));
    CHECK(!Decode(std::string(10000, '[') + "0" + std::string(10000, ']')));
    CHECK(Request("c-1", "room.join", {{"bad_utf8", std::string(1, '\xff')}})
              .empty());
  });
}
