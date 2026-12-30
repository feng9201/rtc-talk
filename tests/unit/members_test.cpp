// Copyright (c) 2026 rtc-rk-win contributors.
/** @file members_test.cpp
 *  @brief Presence baseline, pre-response events, bounds and teardown.
 */
#include <chrono>
#include <string>
#include "member_registry.h"
#include "rtc_client/protocol/message.h"
#include "test.h"
int main() {
  return TestMain([] {
    using Json = rtc_client::protocol::Json;
    rtc_client::engine::MemberRegistry registry;
    rtc_client::engine::MemberRegistry restored;
    restored.Begin("self", "RK");
    CHECK(!restored.RestoreSelf({{"uid", "wrong"}}, true));
    CHECK(restored.RestoreSelf({{"uid", "self"}, {"audio", {{"muted", true}}}},
                               true));
    CHECK(restored.Complete(Json::array()));
    CHECK(restored.snapshot().members.front().muted == true);
    restored.Begin("self", "RK");
    CHECK(restored.RestoreSelf({{"uid", "self"}, {"audio", {{"muted", false}}}},
                               false));
    CHECK(restored.Complete(Json::array()));
    CHECK(restored.snapshot().members.front().muted == true);
    rtc_client::engine::MemberRegistry revoked;
    revoked.Begin("self", "RK");
    revoked.ServerTime(1000, std::chrono::steady_clock::now());
    CHECK(revoked.Floor({{"holder", nullptr}}));
    CHECK(revoked.Context(Json::object(),
                          {{"holder", "self"}, {"expires_at", 60000}}));
    CHECK(revoked.Complete(Json::array()));
    CHECK(revoked.snapshot().has_floor == false);
    CHECK(revoked.Floor({{"holder", "self"}, {"expires_at", 999}}));
    CHECK(revoked.snapshot().has_floor == false);
    registry.Begin("self", "RK");
    CHECK(registry.Context({{"policy", {{"talk_mode", "moderated"}}}},
                           {{"holder", nullptr}}));
    const auto sent = std::chrono::steady_clock::now();
    registry.ServerTime(100000, sent);
    CHECK(registry.Floor({{"holder", "self"}, {"expires_at", 102000}}));
    CHECK(registry.Context(Json::object(), {{"holder", nullptr}}));
    CHECK(registry.Joined({{"uid", "early"}, {"display", "Early"}}));
    CHECK(registry.Left({{"uid", "gone"}}));
    CHECK(registry.Complete(Json::array(
        {{{"uid", "gone"}}, {{"uid", "other"}, {"display", "Other"}}})));
    auto snapshot = registry.snapshot();
    CHECK(snapshot.talk_mode == "moderated" && snapshot.has_floor == true);
    CHECK(!registry.ExpireFloor(sent + std::chrono::milliseconds(1999)));
    CHECK(registry.ExpireFloor(sent + std::chrono::seconds(2)));
    CHECK(registry.snapshot().has_floor == false);
    CHECK(registry.Floor({{"holder", "self"}}));
    CHECK(registry.snapshot().has_floor == false);
    CHECK(registry.Floor({{"holder", "self"}, {"expires_at", 103000}}));
    registry.ServerTime(102000, sent);
    CHECK(registry.ExpireFloor(sent + std::chrono::seconds(1)));
    CHECK(registry.Floor({{"holder", nullptr}}));
    CHECK(registry.snapshot().has_floor == false);
    CHECK(!registry.Floor({{"holder", 7}}));
    CHECK(snapshot.ready && snapshot.generation == 1 &&
          snapshot.members.size() == 3);
    CHECK(snapshot.members[0].uid == "self" &&
          snapshot.members[1].uid == "other" &&
          snapshot.members[2].uid == "early");
    CHECK(registry.Joined({{"uid", "other"}, {"display", "New name"}}));
    CHECK(registry.snapshot().members.size() == 3);
    CHECK(!registry.Joined({{"uid", "bad"}, {"display", 7}}));
    CHECK(registry.snapshot().members.size() == 3);
    CHECK(registry.Updated({{"uid", "other"},
                            {"role", "host"},
                            {"audio", {{"muted", false}}},
                            {"video", {{"camera", false}, {"screen", true}}}}));
    auto media = registry.snapshot().members[1];
    CHECK(media.role == "host" && media.muted == false &&
          media.camera == false && media.screen == true);
    CHECK(registry.Levels(
        {{"levels", Json::array({{{"uid", "other"}, {"level", 0.7}}})}}));
    media = registry.snapshot().members[1];
    CHECK(media.audio_level == 0.7 && media.speaking == true);
    CHECK(!registry.Levels(
        {{"levels", Json::array({{{"uid", "other"}, {"level", 2}}})}}));
    CHECK(registry.snapshot().members[1].audio_level == 0.7);
    registry.ExpireLevels(std::chrono::steady_clock::now() +
                          std::chrono::seconds(3));
    CHECK(!registry.snapshot().members[1].audio_level &&
          registry.snapshot().members[1].speaking == false);
    CHECK(
        !registry.Updated({{"uid", "other"}, {"audio", {{"muted", "false"}}}}));
    CHECK(registry.snapshot().members[1].muted == false);
    CHECK(registry.Updated({{"uid", "other"}, {"audio", {{"muted", true}}}}));
    CHECK(registry.Levels(
        {{"levels", Json::array({{{"uid", "other"}, {"level", 0.7}}})}}));
    CHECK(!registry.snapshot().members[1].audio_level);
    registry.Clear();
    CHECK(!registry.snapshot().ready && registry.snapshot().members.empty());
    CHECK(registry.Joined(Json::object()));  // Ignore inactive-room events.
    registry.Begin("self", "RK");
    CHECK(!registry.Complete(Json::array({{{"uid", "x"}}, {{"uid", "x"}}})));
    CHECK(!registry.snapshot().ready);
    CHECK(!registry.Complete(Json::object()));
    CHECK(!registry.Joined({{"uid", std::string(257, 'x')}}));
    CHECK(registry.Complete(Json::array()));
    CHECK(registry.snapshot().generation == 2 &&
          registry.snapshot().members.size() == 1);
    for (int index = 0; index < 63; ++index) {
      CHECK(registry.Joined({{"uid", "u" + std::to_string(index)}}));
    }
    CHECK(!registry.Joined({{"uid", "overflow"}}));
    registry.Begin("self", "RK");
    for (int index = 0; index < 64; ++index) {
      CHECK(registry.Left({{"uid", "absent"}}));
    }
    CHECK(!registry.Left({{"uid", "overflow"}}));
  });
}
