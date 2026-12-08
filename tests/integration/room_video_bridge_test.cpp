// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_video_bridge_test.cpp
 *  @brief Actual GUI alpha follows current scene acknowledgment, never tracks.
 */
#include "room_video_bridge.h"
#include <QApplication>
#include <QGridLayout>
#include <QImage>
#include <QWidget>
#include <algorithm>
#include <cstring>
#include "room_presence.h"
#include "video_viewport.h"
#include "test.h"
namespace {
void CheckSameMemberSources(QApplication& application) {
  QWidget root;
  root.resize(1280, 800);
  CHECK(rtc_client::ui::EnableVideoWindowAlpha(&root));
  QGridLayout layout(&root);
  auto* camera = new rtc_client::ui::VideoViewport("Peer", "peer", &root);
  layout.addWidget(camera, 0, 0);
  rtc_client::ui::Workspace view{};
  view.stage = &layout;
  root.show();
  application.processEvents();
  rtc_client::frontend::FrontendSnapshot state;
  state.generation = 1;
  state.session.phase = rtc_client::client_gateway::RuntimePhase::kRunning;
  state.members.ready = true;
  state.members.members = {{"peer", "Peer"}};
  state.members.members[0].camera = state.members.members[0].screen = true;
  state.video.enabled = state.video.selected = 1;
  state.video.generation = 7;
  state.video.route_count = 2;
  auto& screen_route = state.video.routes[0];
  std::strcpy(screen_route.uid, "peer");
  std::strcpy(screen_route.mid, "screen-mid");
  std::strcpy(screen_route.producer_id, "screen-p");
  screen_route.source = 2;
  screen_route.width = 1920;
  screen_route.height = 1080;
  state.video.routes[1] = screen_route;
  std::strcpy(state.video.routes[1].mid, "camera-mid");
  std::strcpy(state.video.routes[1].producer_id, "camera-p");
  state.video.routes[1].source = 1;
  state.video.routes[1].width = 1280;
  state.video.routes[1].height = 720;
  rtc_client::ui::RoomVideoBridge bridge;
  rtc_client::RenderScene submitted;
  auto accept = [&](rtc_client::RenderScene scene) {
    submitted = std::move(scene);
    return true;
  };
  auto refresh = [&] {
    application.processEvents();
    bridge.Refresh(view, state, accept);
    application.processEvents();
  };
  for (int i = 0; i < 4; ++i)
    refresh();
  CHECK(submitted.views.size() == 2);
  CHECK(rtc_client::ui::RoomVideoTiles(view).size() == 2);
  CHECK(submitted.views[0].uid == submitted.views[1].uid);
  CHECK(submitted.views[0].id != submitted.views[1].id);
  const auto screen_id = submitted.views[0].id;
  const auto camera_id = submitted.views[1].id;
  auto acknowledge = [&] {
    state.video.scene_revision = state.video.completed_revision =
        submitted.revision;
    for (auto& result : state.video.views)
      result = {};
    for (std::size_t i = 0; i < submitted.views.size(); ++i)
      state.video.views[i] = {submitted.views[i].id, 1};
    refresh();
  };
  acknowledge();
  rtc_client::ui::VideoViewport* screen = nullptr;
  for (auto* tile : rtc_client::ui::RoomVideoTiles(view))
    if (tile->property("video-source").toInt() == 2)
      screen = tile;
  CHECK(screen && screen != camera);
  CHECK(submitted.views[0].rect.y != submitted.views[1].rect.y);
  auto alpha = [&](QWidget* tile) {
    QImage image(root.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    root.render(&image);
    return qAlpha(image.pixel(tile->mapTo(&root, tile->rect().center())));
  };
  CHECK(alpha(camera) == 0 && alpha(screen) == 0);
  std::strcpy(state.video.routes[0].producer_id, "replacement-screen");
  refresh();
  CHECK(alpha(camera) == 0 && alpha(screen) == 255);
  CHECK(submitted.views[0].id == screen_id &&
        submitted.views[1].id == camera_id);
  acknowledge();
  CHECK(alpha(camera) == 0 && alpha(screen) == 0);
  // Swap route order: view ownership must stay with UID+source.
  std::swap(state.video.routes[0], state.video.routes[1]);
  refresh();
  CHECK(submitted.views[0].id == camera_id &&
        submitted.views[1].id == screen_id);
  acknowledge();
  // Stop the screen, retaining camera identity even though it is now route 0.
  state.members.members[0].screen = false;
  state.video.route_count = 1;
  for (int i = 0; i < 4; ++i)
    refresh();
  CHECK(submitted.views.size() == 1 && submitted.views[0].id == camera_id);
  CHECK(rtc_client::ui::RoomVideoTiles(view).size() == 1);
  acknowledge();
  // Restore screen alongside camera, then stop camera without losing screen.
  state.members.members[0].screen = true;
  state.video.route_count = 2;
  for (int i = 0; i < 4; ++i)
    refresh();
  CHECK(submitted.views.size() == 2 && submitted.views[0].id == camera_id);
  acknowledge();
  state.members.members[0].camera = false;
  state.video.routes[0] = state.video.routes[1];
  state.video.route_count = 1;
  for (int i = 0; i < 4; ++i)
    refresh();
  CHECK(submitted.views.size() == 1 && submitted.views[0].mid == "screen-mid");
  acknowledge();
}
}  // namespace
int main(int argc, char** argv) {
  QApplication application(argc, argv);
  return TestMain([&] {
    CheckSameMemberSources(application);
    QWidget root;
    root.resize(320, 240);
    CHECK(rtc_client::ui::EnableVideoWindowAlpha(&root));
    QGridLayout layout(&root);
    auto* tile = new rtc_client::ui::VideoViewport("Name", "peer", &root);
    layout.addWidget(tile, 0, 0);
    rtc_client::ui::Workspace view{};
    view.stage = &layout;
    root.show();
    application.processEvents();
    auto alpha = [&] {
      QImage image(root.size(), QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::transparent);
      root.render(&image);
      return qAlpha(image.pixel(150, 80));
    };
    rtc_client::frontend::FrontendSnapshot state;
    state.generation = 1;
    state.session.phase = rtc_client::client_gateway::RuntimePhase::kRunning;
    state.video.enabled = state.video.selected = 1;
    state.video.generation = 7;
    std::strcpy(state.video.uid, "peer");
    std::strcpy(state.video.mid, "3");
    std::strcpy(state.video.producer_id, "producer");
    rtc_client::ui::RoomVideoBridge bridge;
    rtc_client::RenderScene submitted;
    unsigned calls = 0;
    auto accept = [&](rtc_client::RenderScene scene) {
      ++calls;
      submitted = std::move(scene);
      return true;
    };
    bridge.Refresh(view, state, [](auto) { return false; });
    CHECK(alpha() == 255);
    bridge.Refresh(view, state, accept);
    CHECK(calls == 1 && submitted.revision == 1 && submitted.generation == 7);
    CHECK(submitted.views.size() == 1 && submitted.views[0].uid == "peer");
    // Track presence, API admission and stale ack are insufficient.
    state.video.views[0] = {1, 1};
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 255 && calls == 1);
    state.video.scene_revision = state.video.completed_revision = 1;
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 0);
    // Same MID/UID, different producer: old ack cannot expose the aperture.
    std::strcpy(state.video.producer_id, "replacement");
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 255 && submitted.revision == 2 && calls == 2);
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 255);
    state.video.scene_revision = state.video.completed_revision = 2;
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 0);
    state.video.presenter_status = 5;  // Display connection failure.
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 255);
    state.video.presenter_status = 0;
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 0);
    bridge.Suspend(view, state.generation);
    CHECK(alpha() == 255);
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 255 && calls == 2);
    // A new frontend session is allowed to establish a fresh scene.
    ++state.generation;
    state.video.scene_revision = state.video.completed_revision = 0;
    bridge.Refresh(view, state, accept);
    CHECK(calls == 3 && submitted.revision == 1 && alpha() == 255);
    auto* second =
        new rtc_client::ui::VideoViewport("Camera", "camera-peer", &root);
    layout.addWidget(second, 0, 1);
    root.resize(700, 320);
    application.processEvents();
    state.video.route_count = 2;
    state.video.routes[0].width = 1920;
    state.video.routes[0].height = 1080;
    state.video.routes[1].width = 1280;
    state.video.routes[1].height = 720;
    std::strcpy(state.video.routes[0].uid, "peer");
    std::strcpy(state.video.routes[0].mid, "3");
    std::strcpy(state.video.routes[0].producer_id, "replacement");
    std::strcpy(state.video.routes[1].uid, "camera-peer");
    std::strcpy(state.video.routes[1].mid, "4");
    std::strcpy(state.video.routes[1].producer_id, "camera-producer");
    bridge.Refresh(view, state, accept);
    CHECK(submitted.views.size() == 2 && submitted.views[1].id == 2);
    state.video.scene_revision = state.video.completed_revision =
        submitted.revision;
    state.video.views[0] = {1, 1};
    state.video.views[1] = {2, 1};
    bridge.Refresh(view, state, accept);
    auto second_alpha = [&] {
      QImage image(root.size(), QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::transparent);
      root.render(&image);
      return qAlpha(image.pixel(second->mapTo(&root, QPoint(60, 60))));
    };
    CHECK(alpha() == 0 && second_alpha() == 0);
    state.video.views[1].committed = 0;
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 0 && second_alpha() == 255);
    // Control-plane route invalidation restores opaque Qt before empty scene
    // admission. A stale frame acknowledgment cannot expose the next scene.
    const auto previous = state.video;
    state.video.selected = 0;
    state.video.route_count = 0;
    state.video.scene_revision = 0;
    const auto before_blank = calls;
    bridge.Refresh(view, state, accept);
    CHECK(calls == before_blank + 1 && submitted.views.empty());
    CHECK(alpha() == 255 && second_alpha() == 255);
    const auto blank_revision = submitted.revision;
    state.video = previous;
    state.video.scene_revision = 0;
    state.video.completed_revision = blank_revision;
    bridge.Refresh(view, state, accept);
    CHECK(!submitted.views.empty() && submitted.revision > blank_revision);
    CHECK(alpha() == 255 && second_alpha() == 255);
    const auto new_revision = submitted.revision;
    state.video.scene_revision = state.video.completed_revision = new_revision;
    state.video.views[0].committed = state.video.views[1].committed = 1;
    bridge.Refresh(view, state, accept);
    CHECK(alpha() == 0 && second_alpha() == 0);
  });
}
