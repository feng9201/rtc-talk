// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_scene_poll_test.cpp
 *  @brief Late frames, stale scene replies and bounded polling admission.
 */
#include "video_scene_poll.h"
#include <chrono>
#include "test.h"
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;
int main() {
  return TestMain([] {
    rtc_client::engine::VideoScenePoll poll;
    const rtc_client::engine::VideoScenePoll::Time start{};
    CHECK(!poll.due(start));
    poll.Accept(1, false, start);
    CHECK(poll.due(start));
    poll.Attempted(start);
    CHECK(!poll.due(start + 39ms));
    CHECK(poll.due(start + 40ms));
    // A late IDR still gets cheap cached refresh after the fast window expires.
    CHECK(poll.due(start + 5s));
    poll.Attempted(start + 5s);
    CHECK(!poll.due(start + 5099ms));
    CHECK(poll.due(start + 5100ms));
    rtc_client::media::VideoReceiveStatus ready;
    ready.enabled = ready.sink_bound = true;
    ready.scene_revision = 1;
    ready.renderer.revision = ready.renderer.applied_revision = 1;
    ready.renderer.views[0] = {1, true};
    ready.tracks.resize(1);
    ready.route_widths[0] = 1920;
    ready.route_heights[0] = 1080;
    poll.Accept(2, false, start + 6s);
    poll.Observe(ready);  // Old scene must not cancel the new scene's refresh.
    CHECK(poll.due(start + 6s));
    ready.scene_revision = 2;
    ready.renderer.views[0].committed = false;
    poll.Observe(ready);
    CHECK(poll.due(start + 6s));
    ready.renderer.views[0].committed = true;
    poll.Observe(ready);
    CHECK(!poll.due(start + 60s));
    poll.Accept(3, false, start + 7s);
    poll.Accept(4, true, start + 8s);
    CHECK(!poll.due(start + 60s));
    poll.Accept(5, false, start + 9s);
    poll.Reset();
    CHECK(!poll.due(start + 60s));
  });
}
