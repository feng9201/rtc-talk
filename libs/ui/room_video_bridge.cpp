// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_video_bridge.cpp
 *  @brief Open an aperture only for the acknowledged current scene and route.
 */
#include "room_video_bridge.h"
#include <QGridLayout>
#include <QLabel>
#include <QVariant>
#include <algorithm>
#include <limits>
#include <utility>
#include <vector>
#include "desktop/segmented_control.h"
#include "room_presence.h"
#include "video_viewport.h"
#include "rtc_client/logging/video_startup.h"
namespace rtc_client::ui {
namespace {
void Opaque(Workspace& view, std::uint64_t generation, bool flush = false) {
  for (auto* tile : RoomVideoTiles(view)) {
    tile->SetPresentation(generation, VideoPresentation::kPlaceholder);
    if (flush)
      tile->repaint();
  }
}
bool Same(const RenderScene& left, const RenderScene& right) {
  if (left.generation != right.generation ||
      left.views.size() != right.views.size())
    return false;
  for (std::size_t i = 0; i < left.views.size(); ++i) {
    const auto& a = left.views[i];
    const auto& b = right.views[i];
    if (a.id != b.id || a.mid != b.mid || a.uid != b.uid ||
        a.producer_id != b.producer_id || a.rect.x != b.rect.x ||
        a.rect.y != b.rect.y || a.rect.width != b.rect.width ||
        a.rect.height != b.rect.height)
      return false;
  }
  return true;
}
}  // namespace
void RoomVideoBridge::Suspend(Workspace& view, std::uint64_t generation) {
  suspended_ = true;
  Opaque(view, generation, true);
  scene_.reset();
  source_keys_ = {};
  traced_views_ = 0;
}
void RoomVideoBridge::Refresh(Workspace& view,
                              const frontend::FrontendSnapshot& state,
                              const std::function<bool(RenderScene)>& submit) {
  if (state.generation != frontend_generation_) {
    frontend_generation_ = state.generation;
    suspended_ = false;
    scene_.reset();
    source_keys_ = {};
    revision_ = state.video.requested_revision;
    traced_views_ = 0;
  }
  const auto& video = state.video;
  if (view.stage_hint) {
    view.stage_hint->setText(
        !video.enabled
            ? QStringLiteral("当前无法接收视频")
            : video.decoder_faults && video.decoder_outputs == 0
                  ? QStringLiteral("视频解码不可用，请检查视频源参数")
                  : video.closed || video.presenter_status > 1
                        ? QStringLiteral("视频显示不可用")
                        : video.scene_error
                              ? QStringLiteral("视频显示区域更新失败")
                              : video.selected
                                    ? std::any_of(std::begin(video.views),
                                                  std::end(video.views),
                                                  [](const auto& item) {
                                                    return item.committed != 0;
                                                  })
                                          ? QStringLiteral("正在接收视频")
                                          : QStringLiteral("正在等待视频首帧")
                                    : QStringLiteral("等待视频共享"));
  }
  if (suspended_ ||
      state.session.phase != client_gateway::RuntimePhase::kRunning) {
    Opaque(view, state.generation);
    return;
  }
  std::vector<QString> sharing_uids;
  for (const auto& member : state.members.members)
    if (member.screen.value_or(false))
      sharing_uids.push_back(QString::fromStdString(member.uid));
  for (std::uint32_t route = 0;
       route < video.route_count && route < RTC_CLIENT_VIDEO_ROUTE_CAPACITY;
       ++route) {
    if (video.routes[route].source != 2)
      continue;
    bool off = false;
    for (const auto& member : state.members.members)
      if (member.uid == video.routes[route].uid && member.screen &&
          !*member.screen)
        off = true;
    const auto uid = QString::fromUtf8(video.routes[route].uid);
    if (!off && std::find(sharing_uids.begin(), sharing_uids.end(), uid) ==
                    sharing_uids.end())
      sharing_uids.push_back(uid);
  }
  if (video.route_count == 0 && video.selected && video.source == 2)
    sharing_uids.push_back(QString::fromUtf8(video.uid));
  SyncRoomSources(view, sharing_uids);
  const auto selected_uid =
      view.stage->parentWidget()->property("selected-uid").toString();
  const auto selected_share =
      std::find(sharing_uids.begin(), sharing_uids.end(), selected_uid);
  if (selected_share != sharing_uids.end())
    std::rotate(sharing_uids.begin(), selected_share, selected_share + 1);
  for (auto* tile : RoomVideoTiles(view)) {
    const auto uid = tile->property("peer-uid").toString();
    const auto source = tile->property("video-source").toUInt();
    bool active = false, known = false, routed = false;
    for (const auto& member : state.members.members) {
      if (QString::fromStdString(member.uid) != uid)
        continue;
      const auto value = source == 2 ? member.screen : member.camera;
      if (value) {
        known = true;
        active = *value;
      }
    }
    for (std::uint32_t i = 0;
         i < video.route_count && i < RTC_CLIENT_VIDEO_ROUTE_CAPACITY; ++i)
      routed |= QString::fromUtf8(video.routes[i].uid) == uid &&
                (video.routes[i].source == 2 ? 2u : 1u) == source;
    if (video.route_count == 0 && video.selected)
      routed |= QString::fromUtf8(video.uid) == uid &&
                (video.source == 2 ? 2u : 1u) == source;
    if (!known)
      active = routed;
    if (tile->property("source-active").toBool() != active)
      view.stage->parentWidget()->setProperty("stage-layout-dirty", true);
    tile->setProperty("source-active", active);
    tile->SetPlaceholderText(!active
                                 ? QStringLiteral("摄像头已关闭")
                                 : !routed ? QStringLiteral("当前未接收此画面")
                                           : QStringLiteral("等待画面"));
  }
  ArrangeRoomStage(view,
                   sharing_uids.empty() ? QString() : sharing_uids.front(),
                   state.generation);
  if (view.stage_hint && view.stage_filter &&
      view.stage_filter->CurrentId() == "video" &&
      view.stage->parentWidget()->property("visible-tile-count").toInt() == 0)
    view.stage_hint->setText(QStringLiteral("当前没有开启视频的成员"));
  if (!video.enabled || video.closed) {
    Opaque(view, state.generation);
    return;
  }
  RenderScene desired;
  desired.generation = video.generation;
  desired.revision = 1;  // Final monotonic revision is assigned on admission.
  struct Target {
    VideoViewport* tile;
    std::uint32_t id, route;
  };
  std::vector<Target> targets;
  std::array<SourceKey, 4> next_keys{};
  std::uint32_t reserved = 0;
  const auto count =
      video.route_count > 0 ? video.route_count : video.selected ? 1u : 0u;
  if (count > RTC_CLIENT_VIDEO_ROUTE_CAPACITY) {
    Opaque(view, state.generation);
    return;
  }
  // Reserve IDs for all retained logical sources before allocating new ones.
  // A route reordering must not move another source into an occupied view.
  for (std::uint32_t route = 0; route < count; ++route) {
    const auto uid = QString::fromUtf8(
        video.route_count ? video.routes[route].uid : video.uid);
    const auto source =
        (video.route_count ? video.routes[route].source : video.source) == 2
            ? 2u
            : 1u;
    for (std::size_t i = 0; i < source_keys_.size(); ++i)
      if (source_keys_[i].uid == uid && source_keys_[i].source == source)
        reserved |= 1u << i;
  }
  for (std::uint32_t route = 0; route < count; ++route) {
    const auto* uid = video.route_count ? video.routes[route].uid : video.uid;
    const auto* mid = video.route_count ? video.routes[route].mid : video.mid;
    const auto* producer =
        video.route_count ? video.routes[route].producer_id : video.producer_id;
    const auto source =
        (video.route_count ? video.routes[route].source : video.source) == 2
            ? 2u
            : 1u;
    bool explicitly_off = false;
    for (const auto& member : state.members.members) {
      if (member.uid != uid)
        continue;
      const auto active = source == 2 ? member.screen : member.camera;
      if (active && !*active)
        explicitly_off = true;
    }
    if (explicitly_off)
      continue;
    for (auto* tile : RoomVideoTiles(view)) {
      if (!tile ||
          tile->property("peer-uid").toString() != QString::fromUtf8(uid) ||
          tile->property("video-source").toUInt() != source)
        continue;
      const auto geometry = tile->geometry_snapshot();
      auto rect = geometry.global_rect;
      if (!geometry.visible || geometry.global_clip != rect)
        break;
      const auto width =
          video.route_count ? video.routes[route].width : video.width;
      const auto height =
          video.route_count ? video.routes[route].height : video.height;
      if (width > 0 && height > 0 && width <= 8192 && height <= 8192) {
        const auto size =
            QSize(static_cast<int>(width), static_cast<int>(height))
                .scaled(rect.size(), Qt::KeepAspectRatio);
        rect =
            QRect(rect.topLeft() + QPoint((rect.width() - size.width()) / 2,
                                          (rect.height() - size.height()) / 2),
                  size);
      }
      std::uint32_t id = 0;
      for (std::size_t i = 0; i < source_keys_.size(); ++i)
        if (source_keys_[i].uid == QString::fromUtf8(uid) &&
            source_keys_[i].source == source)
          id = static_cast<std::uint32_t>(i + 1);
      if (id == 0) {
        for (std::size_t i = 0; i < next_keys.size(); ++i)
          if (!(reserved & (1u << i)) && next_keys[i].uid.isEmpty()) {
            id = static_cast<std::uint32_t>(i + 1);
            break;
          }
      }
      if (id == 0)
        continue;
      next_keys[id - 1] = {QString::fromUtf8(uid), source};
      desired.views.push_back(
          {id,
           mid,
           producer,
           uid,
           {rect.x(), rect.y(), rect.width(), rect.height()}});
      targets.push_back({tile, id, route});
      break;
    }
  }
  const bool invalidated = scene_ && video.scene_revision == 0 &&
                           video.completed_revision >= scene_->revision &&
                           video.scene_error == 0;
  if (!scene_ || !Same(*scene_, desired) || invalidated) {
    for (auto* tile : RoomVideoTiles(view)) {
      bool retained = false;
      if (scene_ && scene_->generation == desired.generation) {
        for (const auto& next : desired.views) {
          if (tile->property("peer-uid").toString() !=
                  QString::fromStdString(next.uid) ||
              tile->property("video-source").toUInt() !=
                  next_keys[next.id - 1].source) {
            continue;
          }
          for (const auto& previous : scene_->views) {
            retained |= Same({scene_->generation, 1, {previous}},
                             {desired.generation, 1, {next}});
          }
        }
      }
      if (!retained) {
        tile->SetPresentation(state.generation,
                              VideoPresentation::kPlaceholder);
        tile->repaint();
      }
    }
    revision_ = std::max(revision_, video.requested_revision);
    if (revision_ == std::numeric_limits<std::uint64_t>::max())
      return;
    desired.revision = revision_ + 1;
    if (submit && submit(desired)) {
      ++revision_;
      scene_ = std::move(desired);
      source_keys_ = std::move(next_keys);
      traced_views_ = 0;
    }
    return;
  }
  for (const auto& target : targets) {
    bool committed = false;
    for (const auto& result : video.views)
      committed |= result.id == target.id && result.committed;
    const auto route = target.route;
    const bool sized =
        video.route_count == 0 ||
        (route < video.route_count && video.routes[route].width > 0 &&
         video.routes[route].height > 0);
    const bool ready = sized && video.scene_revision == scene_->revision &&
                       video.completed_revision == scene_->revision &&
                       video.scene_error == 0 && video.presenter_status == 0 &&
                       committed;
    target.tile->SetPresentation(state.generation,
                                 ready ? VideoPresentation::kPresenting
                                       : VideoPresentation::kPlaceholder);
    const auto bit = 1u << (target.id - 1);
    if (ready && !(traced_views_ & bit)) {
      traced_views_ |= bit;
      logging::EmitVideoStage(
          logging::VideoStage::kQtReady, state.generation, scene_->revision,
          target.id, video.route_count ? video.routes[route].mid : video.mid);
    }
  }
}
}  // namespace rtc_client::ui
