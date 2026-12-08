// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_presence.cpp
 *  @brief Windows MemberRow and VideoTile placeholder adaptation; no fake
 * media.
 */
#include "room_presence.h"
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLinearGradient>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPointer>
#include <QScrollArea>
#include <QVBoxLayout>
#include <QVariant>
#include <algorithm>
#include <utility>
#include "desktop/segmented_control.h"
#include "desktop/theme.h"
#include "member_row.h"
#include "video_viewport.h"
namespace rtc_client::ui {
void UpdateMediaMode(Workspace& view, const rtc_client_media_mode_v1& state) {
  const auto actual = state.actual == RTC_CLIENT_MODE_SFU
                          ? QStringLiteral("SFU")
                          : state.actual == RTC_CLIENT_MODE_P2P
                                ? QStringLiteral("P2P")
                                : QStringLiteral("未协商");
  view.media_mode->setText(QStringLiteral("媒体模式：%1").arg(actual));
  const auto preference = state.preference == RTC_CLIENT_PREFERENCE_SFU
                              ? QStringLiteral("仅 SFU")
                              : QStringLiteral("自动");
  view.media_mode->setToolTip(
      QStringLiteral("配置偏好：%1；模式确认不代表媒体已到达。%2")
          .arg(preference, state.p2p_supported
                               ? QString()
                               : QStringLiteral("此构建不支持 P2P。")));
}
std::vector<VideoViewport*> RoomVideoTiles(const Workspace& view) {
  std::vector<VideoViewport*> result;
  if (!view.stage || !view.stage->parentWidget())
    return result;
  for (auto* widget :
       view.stage->parentWidget()->findChildren<QWidget*>("video-viewport"))
    result.push_back(static_cast<VideoViewport*>(widget));
  std::stable_sort(result.begin(), result.end(),
                   [](const auto* left, const auto* right) {
                     return left->property("member-order").toInt() <
                            right->property("member-order").toInt();
                   });
  return result;
}
void SyncRoomSources(Workspace& view,
                     const std::vector<QString>& sharing_uids) {
  if (!view.stage || !view.stage->parentWidget())
    return;
  bool changed = false;
  for (auto* tile : RoomVideoTiles(view)) {
    if (tile->property("video-source").toInt() == 2 &&
        std::find(sharing_uids.begin(), sharing_uids.end(),
                  tile->property("peer-uid").toString()) ==
            sharing_uids.end()) {
      delete tile;
      changed = true;
    }
  }
  for (const auto& uid : sharing_uids) {
    VideoViewport* camera = nullptr;
    VideoViewport* screen = nullptr;
    for (auto* tile : RoomVideoTiles(view)) {
      if (tile->property("peer-uid").toString() != uid)
        continue;
      if (tile->property("video-source").toInt() == 2)
        screen = tile;
      else
        camera = tile;
    }
    if (!camera)
      continue;
    if (screen) {
      screen->SetPeerName(camera->peer_name() + QStringLiteral(" · 共享"));
      screen->setProperty("member-order",
                          camera->property("member-order").toInt() + 1);
      continue;
    }
    screen = new VideoViewport(camera->peer_name() + QStringLiteral(" · 共享"),
                               uid, view.stage->parentWidget());
    screen->setProperty("video-source", 2);
    screen->setProperty("member-order",
                        camera->property("member-order").toInt() + 1);
    changed = true;
  }
  if (changed)
    view.stage->parentWidget()->setProperty("stage-layout-dirty", true);
}
void ArrangeRoomStage(Workspace& view, QString sharing_uid,
                      std::uint64_t generation) {
  auto* content = view.stage->parentWidget();
  const bool video_only =
      view.stage_filter && view.stage_filter->CurrentId() == "video";
  const bool focus =
      view.stage_layout && view.stage_layout->CurrentId() == "focus";
  const auto selected_uid = content->property("selected-uid").toString();
  const auto selected_source = content->property("selected-source").toUInt();
  const auto all_tiles = RoomVideoTiles(view);
  auto tiles = all_tiles;
  tiles.erase(std::remove_if(tiles.begin(), tiles.end(),
                             [video_only](auto* tile) {
                               return video_only &&
                                      !tile->property("source-active").toBool();
                             }),
              tiles.end());
  for (auto* tile : all_tiles) {
    const auto uid = tile->property("peer-uid").toString();
    const auto source = tile->property("video-source").toUInt();
    tile->SetSelected(uid == selected_uid && source == selected_source);
    if (!tile->has_activation_handler()) {
      const QPointer<QWidget> target(content);
      const QPointer<SegmentedControl> control(view.stage_layout);
      tile->SetActivationHandler(
          [target, control, uid, source](bool request_focus) {
            if (!target)
              return;
            target->setProperty("selected-uid", uid);
            target->setProperty("selected-source", source);
            target->setProperty("stage-layout-dirty", true);
            if (request_focus && control)
              control->SetCurrentId("focus");
          });
    }
    if (std::find(tiles.begin(), tiles.end(), tile) == tiles.end()) {
      tile->SetPresentation(generation, VideoPresentation::kPlaceholder);
      tile->repaint();
      tile->hide();
    }
  }
  content->setProperty("visible-tile-count", static_cast<int>(tiles.size()));
  VideoViewport* hero = nullptr;
  for (auto* tile : tiles)
    if (tile->property("peer-uid").toString() == sharing_uid &&
        tile->property("video-source").toInt() == 2)
      hero = tile;
  const bool shared = hero != nullptr;
  if (!hero)
    sharing_uid.clear();
  if (!hero && focus && !tiles.empty()) {
    for (auto* tile : tiles)
      if (tile->property("peer-uid").toString() == selected_uid &&
          tile->property("video-source").toUInt() == selected_source)
        hero = tile;
    if (!hero)
      hero = tiles.front();
  }
  const auto hero_uid =
      hero ? hero->property("peer-uid").toString() : QString();
  const auto hero_source = hero ? hero->property("video-source").toUInt() : 0;
  const auto mode =
      shared ? QStringLiteral("shared")
             : hero ? QStringLiteral("focus") : QStringLiteral("grid");
  const bool same_hero =
      content->property("hero-uid").toString() == hero_uid &&
      content->property("hero-source").toUInt() == hero_source &&
      content->property("stage-mode").toString() == mode;
  const bool same_filter =
      content->property("stage-video-only").toBool() == video_only;
  if (same_hero && same_filter &&
      !content->property("stage-layout-dirty").toBool())
    return;
  if (hero && same_hero && tiles.size() > 1) {
    auto* scroll = content->findChild<QScrollArea*>("video-thumbnails");
    auto* strip = scroll ? scroll->widget() : nullptr;
    auto* layout = strip ? strip->layout() : nullptr;
    if (layout) {
      while (auto* item = layout->takeAt(0))
        delete item;
      for (auto* tile : tiles) {
        if (tile == hero)
          continue;
        tile->setFixedSize(224, 126);
        layout->addWidget(tile);
        tile->show();
      }
      static_cast<QBoxLayout*>(layout)->addStretch();
      content->setProperty("stage-video-only", video_only);
      content->setProperty("stage-layout-dirty", false);
      return;  // Filtering thumbnails does not detach the main shared surface.
    }
  }
  // Reparent hidden tiles too: deleting the old scroll must not delete them.
  for (auto* tile : all_tiles) {
    tile->SetPresentation(generation, VideoPresentation::kPlaceholder);
    tile->repaint();
    if (auto* layout = tile->parentWidget()->layout())
      layout->removeWidget(tile);
    tile->setParent(content);
    tile->setMinimumSize(150, 160);
    tile->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);
  }
  while (auto* item = view.stage->takeAt(0)) {
    delete item->widget();  // Tiles have all been reparented above.
    delete item;
  }
  for (int row = 0; row < view.stage->rowCount(); ++row) {
    view.stage->setRowStretch(row, 0);
    view.stage->setRowMinimumHeight(row, 0);
  }
  for (int column = 0; column < view.stage->columnCount(); ++column) {
    view.stage->setColumnStretch(column, 0);
    view.stage->setColumnMinimumWidth(column, 0);
  }
  if (hero) {
    view.stage->addWidget(hero, 0, 0, 1, shared ? 2 : 1);
    view.stage->setColumnStretch(0, shared ? 1 : 3);
    view.stage->setRowStretch(0, 1);
    if (tiles.size() > 1) {
      auto* scroll = new QScrollArea(content);
      scroll->setObjectName("video-thumbnails");
      scroll->setFrameShape(QFrame::NoFrame);
      scroll->setWidgetResizable(true);
      scroll->setVerticalScrollBarPolicy(shared ? Qt::ScrollBarAlwaysOff
                                                : Qt::ScrollBarAsNeeded);
      scroll->setHorizontalScrollBarPolicy(shared ? Qt::ScrollBarAsNeeded
                                                  : Qt::ScrollBarAlwaysOff);
      if (shared)
        scroll->setFixedHeight(150);
      else
        scroll->setFixedWidth(248);
      auto* strip = new QWidget(scroll);
      QBoxLayout* layout =
          shared ? static_cast<QBoxLayout*>(new QHBoxLayout(strip))
                 : static_cast<QBoxLayout*>(new QVBoxLayout(strip));
      layout->setContentsMargins(0, 0, 0, 4);
      layout->setSpacing(12);
      auto thumbnails = tiles;
      if (view.uid) {
        const auto self = view.uid->text();
        std::stable_sort(
            thumbnails.begin(), thumbnails.end(),
            [&](const auto* left, const auto* right) {
              return left->property("peer-uid").toString() != self &&
                     right->property("peer-uid").toString() == self;
            });
      }
      for (auto* tile : thumbnails) {
        if (tile == hero)
          continue;
        tile->setFixedSize(224, 126);
        layout->addWidget(tile, 0, Qt::AlignTop);
        tile->show();
      }
      layout->addStretch();
      scroll->setWidget(strip);
      view.stage->addWidget(scroll, shared ? 1 : 0, shared ? 0 : 1, 1,
                            shared ? 2 : 1);
      scroll->show();
    }
    hero->show();
  } else {
    const auto columns = tiles.size() <= 1 ? 1u : tiles.size() <= 4 ? 2u : 3u;
    for (std::size_t i = 0; i < tiles.size(); ++i) {
      const auto row = static_cast<int>(i / columns);
      const auto column = static_cast<int>(i % columns);
      view.stage->addWidget(tiles[i], row, column);
      view.stage->setRowStretch(row, 1);
      view.stage->setColumnStretch(column, 1);
      tiles[i]->show();
    }
  }
  content->setProperty("sharing-uid", sharing_uid);
  content->setProperty("hero-uid", hero_uid);
  content->setProperty("hero-source", hero_source);
  content->setProperty("stage-mode", mode);
  content->setProperty("stage-video-only", video_only);
  content->setProperty("stage-layout-dirty", false);
  view.stage->activate();
}
void UpdateRoomPresence(Workspace& view,
                        const application::MembersSnapshot& state) {
  if (view.member_policy) {
    view.member_policy->setText(
        !state.ready
            ? QStringLiteral("发言状态待同步")
            : state.talk_mode == "free"
                  ? QStringLiteral("自由发言 · 本机麦克风关闭")
                  : !state.has_floor
                        ? QStringLiteral("发言状态待同步")
                        : *state.has_floor
                              ? QStringLiteral("发言权：已授予（麦克风不可用）")
                              : QStringLiteral("发言权：未授予"));
  }
  bool same = state.ready &&
              view.members->count() == static_cast<int>(state.members.size());
  for (int i = 0; same && i < view.members->count(); ++i)
    same =
        view.members->item(i)->data(Qt::UserRole).toString() ==
        QString::fromStdString(state.members[static_cast<std::size_t>(i)].uid);
  if (same) {
    const auto tiles = RoomVideoTiles(view);
    for (int i = 0; i < view.members->count(); ++i) {
      const auto& member = state.members[static_cast<std::size_t>(i)];
      auto* row =
          static_cast<QFrame*>(view.members->itemWidget(view.members->item(i)));
      const bool self = QString::fromStdString(member.uid) == view.uid->text();
      UpdateMemberRow(row, member, self);
      auto name = QString::fromStdString(
          member.display.empty() ? member.uid : member.display);
      if (self)
        name += QStringLiteral("（我）");
      for (auto* tile : tiles)
        if (tile->property("peer-uid").toString() ==
            QString::fromStdString(member.uid))
          tile->SetPeerName(name + (tile->property("video-source").toInt() == 2
                                        ? QStringLiteral(" · 共享")
                                        : QString()));
    }
    return;  // Level/media changes must not destroy live video apertures.
  }
  view.members->clear();
  const auto previous = RoomVideoTiles(view);
  for (auto* tile : previous) {
    const auto uid = tile->property("peer-uid").toString();
    if (!state.ready ||
        std::none_of(state.members.begin(), state.members.end(),
                     [&](const auto& member) {
                       return QString::fromStdString(member.uid) == uid;
                     })) {
      delete tile;
    }
  }
  view.stage->parentWidget()->setProperty("stage-layout-dirty", true);
  if (!state.ready) {
    while (auto* item = view.stage->takeAt(0)) {
      delete item->widget();
      delete item;
    }
    return;
  }
  view.members->setSpacing(8);
  int index = 0;
  for (const auto& member : state.members) {
    const auto uid = QString::fromStdString(member.uid);
    auto name = QString::fromStdString(member.display.empty() ? member.uid
                                                              : member.display);
    if (uid == view.uid->text()) {
      name += QStringLiteral("（我）");
    }
    auto* row = CreateMemberRow(view.members);
    UpdateMemberRow(row, member, uid == view.uid->text());
    auto* item = new QListWidgetItem(view.members);
    item->setData(Qt::UserRole, uid);
    item->setSizeHint(QSize(270, 88));
    view.members->setItemWidget(item, row);
    VideoViewport* tile = nullptr;
    for (auto* current : RoomVideoTiles(view)) {
      if (current->property("peer-uid").toString() == uid &&
          current->property("video-source").toInt() != 2) {
        tile = current;
        break;
      }
    }
    if (!tile) {
      tile = new VideoViewport(name, uid, view.stage->parentWidget());
    } else {
      tile->SetPeerName(name);
    }
    tile->setProperty("member-order", index * 2);
    ++index;
  }
  ArrangeRoomStage(
      view, view.stage->parentWidget()->property("sharing-uid").toString(),
      std::max<std::uint64_t>(1, state.generation));
}
}  // namespace rtc_client::ui
