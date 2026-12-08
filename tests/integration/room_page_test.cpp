// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_page_test.cpp
 *  @brief Real page widgets project bounded presence and clear stale data.
 */
#include <QAbstractButton>
#include <QApplication>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGridLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMouseEvent>
#include <QPointer>
#include <QProgressBar>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QWidget>
#include "desktop/segmented_control.h"
#include "room_presence.h"
#include "room_video_bridge.h"
#include "workspace.h"
#include "test.h"
namespace {
void CheckStageInteraction(QApplication& application) {
  QCommandLineParser arguments;
  for (const auto& name : {"config", "uid", "room", "display"})
    arguments.addOption(QCommandLineOption(name, name, "value"));
  arguments.addOption(QCommandLineOption("development-auth", "development"));
  arguments.addOption(
      QCommandLineOption("allow-insecure-development", "development"));
  CHECK(arguments.parse({"test", "--uid", "self"}));
  QWidget root;
  root.resize(1280, 800);
  auto view = rtc_client::ui::CreateWorkspace(&root, arguments);
  view.pages->setCurrentIndex(1);
  root.show();
  application.processEvents();
  rtc_client::frontend::FrontendSnapshot state;
  state.generation = 1;
  state.session.phase = rtc_client::client_gateway::RuntimePhase::kRunning;
  state.members.ready = true;
  state.members.members = {
      {"self", "RK"}, {"first", "First"}, {"second", "Second"}};
  state.members.members[1].camera = state.members.members[2].camera = true;
  rtc_client::ui::RoomVideoBridge bridge;
  auto refresh = [&] {
    rtc_client::ui::UpdateRoomPresence(view, state.members);
    bridge.Refresh(view, state, {});
    application.processEvents();
  };
  refresh();
  QPointer<rtc_client::ui::VideoViewport> self, first, second;
  for (auto* tile : rtc_client::ui::RoomVideoTiles(view)) {
    const auto uid = tile->property("peer-uid").toString();
    if (uid == "self")
      self = tile;
    if (uid == "first")
      first = tile;
    if (uid == "second")
      second = tile;
  }
  CHECK(self && first && second && view.stage_filter && view.stage_layout);
  view.stage_filter->SetCurrentId("video");
  refresh();
  CHECK(self->isHidden() && !first->isHidden() && !second->isHidden());
  CHECK(view.members->count() == 3 &&
        rtc_client::ui::RoomVideoTiles(view).size() == 3);
  QMouseEvent focus(QEvent::MouseButtonDblClick, QPointF(30, 30),
                    Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
  QApplication::sendEvent(second, &focus);
  refresh();
  CHECK(view.stage_layout->CurrentId() == "focus");
  CHECK(view.stage->parentWidget()->property("stage-mode").toString() ==
        "focus");
  CHECK(view.stage->itemAtPosition(0, 0)->widget() == second);
  state.members.members[1].camera = state.members.members[2].camera = false;
  refresh();
  CHECK(self && first && second && view.stage->count() == 0);
  CHECK(view.stage_hint->text().contains(QStringLiteral("没有开启视频")));
  state.members.members[1].camera = true;
  refresh();
  CHECK(view.stage->itemAtPosition(0, 0)->widget() == first);
  CHECK(!root.findChild<QScrollArea*>("video-thumbnails"));
  view.stage_filter->SetCurrentId("all");
  refresh();
  CHECK(!self->isHidden() && !second->isHidden());
  state.members.members[1].screen = true;
  refresh();
  CHECK(view.stage->parentWidget()->property("stage-mode").toString() ==
        "shared");
  CHECK(view.stage->itemAtPosition(0, 0)
            ->widget()
            ->property("video-source")
            .toInt() == 2);
  CHECK(view.stage_layout->CurrentId() ==
        "focus");  // Sharing overrides, not erases, the preference.
  CHECK(view.members->count() == 3);
}
}  // namespace
int main(int argc, char** argv) {
  QApplication application(argc, argv);
  return TestMain([&] {
    CheckStageInteraction(application);
    QCommandLineParser arguments;
    for (const auto& name : {"config", "uid", "room", "display"}) {
      arguments.addOption(QCommandLineOption(name, name, "value"));
    }
    arguments.addOption(QCommandLineOption("development-auth", "development"));
    arguments.addOption(
        QCommandLineOption("allow-insecure-development", "development"));
    CHECK(arguments.parse({"test", "--uid", "self"}));
    QWidget owner;
    auto view = rtc_client::ui::CreateWorkspace(&owner, arguments);
    CHECK(view.gain && view.gain_value && view.mute);
    CHECK(view.media_preference->count() == 2);
    auto* modes =
        qobject_cast<QStandardItemModel*>(view.media_preference->model());
    CHECK(modes && modes->item(0)->isEnabled() && modes->item(1)->isEnabled());
    CHECK(view.media_preference->findData(2) == -1);
    rtc_client_media_mode_v1 media_mode{};
    rtc_client::ui::UpdateMediaMode(view, media_mode);
    CHECK(view.media_mode->text().contains(QStringLiteral("未协商")));
    media_mode.preference = RTC_CLIENT_PREFERENCE_AUTO;
    media_mode.actual = RTC_CLIENT_MODE_SFU;
    rtc_client::ui::UpdateMediaMode(view, media_mode);
    CHECK(view.media_mode->text() == QStringLiteral("媒体模式：SFU"));
    CHECK(view.media_mode->toolTip().contains(QStringLiteral("自动")));
    media_mode.actual = RTC_CLIENT_MODE_UNKNOWN;
    rtc_client::ui::UpdateMediaMode(view, media_mode);
    CHECK(view.media_mode->text().contains(QStringLiteral("未协商")));
    auto* mic = owner.findChild<QAbstractButton*>("room-microphone");
    auto* input = owner.findChild<QComboBox*>("room-microphone-device");
    CHECK(mic && !mic->isEnabled() && input && !input->isEnabled());
    view.gain->setValue(0);
    CHECK(view.gain_value->text() == "0%");
    view.gain->setValue(25);
    CHECK(view.gain_value->text() == "25%");
    rtc_client::application::MembersSnapshot snapshot;
    snapshot.ready = true;
    snapshot.talk_mode = "free";
    snapshot.members = {{"self", "RK"}, {"remote", "Remote"}};
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(view.members->count() == 2 && view.stage->count() == 2);
    CHECK(view.member_policy->text() ==
          QStringLiteral("自由发言 · 本机麦克风关闭"));
    QPointer<QWidget> live_video = view.stage->itemAt(1)->widget();
    auto& remote = snapshot.members[1];
    remote.role = "host";
    remote.muted = false;
    remote.camera = false;
    remote.screen = true;
    remote.audio_level = 0.65;
    remote.speaking = true;
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(live_video && live_video == view.stage->itemAt(1)->widget());
    auto* row = view.members->itemWidget(view.members->item(1));
    CHECK(row->findChild<QLabel*>("member-state")
              ->text()
              .contains(QStringLiteral("共享中")));
    CHECK(row->findChild<QLabel*>("Pill")->text() == QStringLiteral("主持人"));
    CHECK(row->findChild<QProgressBar*>("MemberLevel")->value() == 65);
    CHECK(row->property("speaking").toBool());
    rtc_client::ui::SyncRoomSources(view, {QStringLiteral("remote")});
    QPointer<QWidget> sharing_video;
    for (auto* tile : rtc_client::ui::RoomVideoTiles(view))
      if (tile->property("video-source").toInt() == 2)
        sharing_video = tile;
    CHECK(sharing_video && live_video && sharing_video != live_video);
    CHECK(view.members->count() == 2);  // Source tiles do not add members.
    rtc_client::ui::ArrangeRoomStage(view, QStringLiteral("remote"), 1);
    CHECK(rtc_client::ui::RoomVideoTiles(view).size() == 3);
    CHECK(view.stage->itemAtPosition(0, 0)->widget() == sharing_video);
    CHECK(owner.findChild<QWidget*>("video-thumbnails"));
    auto* compact = rtc_client::ui::RoomVideoTiles(view).front();
    CHECK(compact->size() == QSize(224, 126));
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(sharing_video &&
          view.stage->itemAtPosition(0, 0)->widget() == sharing_video);

    QPointer<QWidget> thumbnails =
        owner.findChild<QWidget*>("video-thumbnails");
    const auto hero_geometry = sharing_video->geometry();
    snapshot.members.push_back({"camera", "Camera"});
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(sharing_video &&
          view.stage->itemAtPosition(0, 0)->widget() == sharing_video);
    CHECK(sharing_video->geometry() == hero_geometry);
    CHECK(thumbnails &&
          owner.findChild<QWidget*>("video-thumbnails") == thumbnails);
    snapshot.members.pop_back();
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(sharing_video &&
          view.stage->itemAtPosition(0, 0)->widget() == sharing_video);
    CHECK(sharing_video->geometry() == hero_geometry);
    CHECK(thumbnails &&
          owner.findChild<QWidget*>("video-thumbnails") == thumbnails);

    snapshot.members.pop_back();
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(view.members->count() == 1 && view.stage->count() == 1);
    snapshot.ready = false;
    snapshot.members.clear();
    rtc_client::ui::UpdateRoomPresence(view, snapshot);
    CHECK(view.members->count() == 0 && view.stage->count() == 0);
  });
}
