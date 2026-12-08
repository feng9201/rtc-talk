// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_scene_test.cpp
 *  @brief Scene admission bounds and identities before SDK side effects.
 */
#include <climits>
#include <string>
#include "rtc_client/media/video_receive.h"
#include "test.h"
int main() {
  return TestMain([] {
    using rtc_client::media::ValidVideoScene;
    using rtc_client::media::ReadyVideoScene;
    using rtc_client::media::RemoteKind;
    using rtc_client::media::RemoteSource;
    using rtc_client::media::RemoteTrack;
    using rtc_client::media::SelectVisibleVideos;
    const RemoteTrack camera{"camera-mid",       "camera-c",
                             "camera-p",         "peer",
                             RemoteKind::kVideo, RemoteSource::kCamera};
    auto screen = camera;
    screen.mid = "screen-mid";
    screen.producer_id = "screen-p";
    screen.source = RemoteSource::kScreen;
    auto other = camera;
    other.uid = "other";
    auto selected = SelectVisibleVideos({other, camera, screen, camera});
    CHECK(selected.size() == 2 && selected[0].source == RemoteSource::kScreen);
    CHECK(selected[0].uid == selected[1].uid &&
          selected[1].source == RemoteSource::kCamera);
    screen.active = false;
    selected = SelectVisibleVideos({camera, screen});
    CHECK(selected.size() == 1 && selected[0].source == RemoteSource::kCamera);
    rtc_client::media::VideoReceiveStatus status;
    CHECK(!ReadyVideoScene(status, 1));
    status.enabled = true;
    status.scene_revision = 1;
    status.sink_bound = true;
    status.tracks.push_back({"3", "consumer", "producer", "peer"});
    status.route_widths[0] = 320;
    status.route_heights[0] = 240;
    status.renderer.revision = status.renderer.applied_revision = 7;
    status.renderer.views[0] = {1, true};
    CHECK(ReadyVideoScene(status, 1));
    CHECK(!ReadyVideoScene(status, 2));
    status.renderer.views[0].committed = false;
    CHECK(!ReadyVideoScene(status, 1));
    status.renderer.views[0].committed = true;
    status.route_widths[0] = 0;
    CHECK(!ReadyVideoScene(status, 1));
    status.route_widths[0] = 320;
    status.renderer.closed = true;
    CHECK(!ReadyVideoScene(status, 1));
    rtc_client::RenderScene scene{1, 1, {}};
    CHECK(ValidVideoScene(scene));
    scene.views.push_back({1, "3", "producer", "peer", {0, 0, 320, 240}});
    CHECK(ValidVideoScene(scene));
    auto invalid = scene;
    invalid.generation = 0;
    CHECK(!ValidVideoScene(invalid));
    invalid = scene;
    invalid.views.push_back(scene.views.front());
    CHECK(!ValidVideoScene(invalid));
    invalid = scene;
    invalid.views[0].rect = {INT_MAX, 0, INT_MAX, 100};
    CHECK(!ValidVideoScene(invalid));
    invalid = scene;
    invalid.views[0].rect.width = 0;
    CHECK(!ValidVideoScene(invalid));
    invalid = scene;
    invalid.views[0].uid = std::string("bad\0uid", 7);
    CHECK(!ValidVideoScene(invalid));
    invalid = scene;
    invalid.views[0].producer_id.assign(257, 'a');
    CHECK(!ValidVideoScene(invalid));
  });
}
