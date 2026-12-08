// Copyright (c) 2026 rtc-rk-win contributors.
/** @file remote_tracks_test.cpp
 *  @brief Real SFU identity schema, MID reuse and atomic invalidation.
 */
#include "remote_tracks.h"
#include <string>
#include "test.h"
namespace {
using Json = rtc_client::protocol::Json;
Json Consumer() {
  return {{"mid", "3"},     {"consumer_id", "c-yy"}, {"producer_id", "p-xx"},
          {"uid", "u1002"}, {"kind", "video"},       {"source", "screen"}};
}
}  // namespace
int main() {
  return TestMain([] {
    using rtc_client::engine::ParseRemoteTracks;
    Json offer = {{"consumers", Json::array({Consumer()})},
                  {"closed", Json::array({"1"})}};
    auto tracks = ParseRemoteTracks(offer);
    CHECK(tracks && tracks->size() == 1);
    CHECK(tracks->front().uid == "u1002" && tracks->front().mid == "3");
    CHECK(tracks->front().source == rtc_client::media::RemoteSource::kScreen);
    // Reused MID gets the new owner's full snapshot, never the old UID.
    offer["consumers"][0]["uid"] = "u1003";
    CHECK(ParseRemoteTracks(offer)->front().uid == "u1003");
    for (const auto* field :
         {"mid", "consumer_id", "producer_id", "uid", "kind", "source"}) {
      auto invalid = offer;
      invalid["consumers"][0].erase(field);
      CHECK(!ParseRemoteTracks(invalid));
    }
    for (const auto* field : {"mid", "consumer_id", "producer_id"}) {
      auto second = Consumer();
      second["mid"] = "4";
      second["consumer_id"] = "c-other";
      second["producer_id"] = "p-other";
      second[field] = offer["consumers"][0][field];
      auto invalid = offer;
      invalid["consumers"].push_back(second);
      CHECK(!ParseRemoteTracks(invalid));
    }
    auto invalid = offer;
    invalid["closed"].push_back("3");
    CHECK(!ParseRemoteTracks(invalid));
    invalid = offer;
    invalid["closed"].push_back("1");
    CHECK(!ParseRemoteTracks(invalid));
    invalid = offer;
    invalid["consumers"][0]["source"] = "mic";
    CHECK(!ParseRemoteTracks(invalid));
    invalid["consumers"][0]["kind"] = "audio";
    CHECK(ParseRemoteTracks(invalid));
    invalid["consumers"][0]["uid"] = std::string("bad\0uid", 7);
    CHECK(!ParseRemoteTracks(invalid));
    CHECK(ParseRemoteTracks(Json::object())->empty());
    CHECK(!ParseRemoteTracks(Json::array()));
    CHECK(!ParseRemoteTracks({{"consumers", Json::object()}}));
    CHECK(ParseRemoteTracks({{"consumers", Json::array()}})->empty());
    invalid = offer;
    invalid["consumers"][0]["uid"] = std::string(257, 'x');
    CHECK(!ParseRemoteTracks(invalid));
  });
}
