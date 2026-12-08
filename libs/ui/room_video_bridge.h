// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_video_bridge.h
 *  @brief GUI geometry and opaque/transparent state over typed app controls.
 */
#ifndef RTC_RK_CLIENT_UI_ROOM_VIDEO_BRIDGE_H_
#define RTC_RK_CLIENT_UI_ROOM_VIDEO_BRIDGE_H_
#include <QString>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include "workspace.h"
#include "rtc_client/frontend/session_host.h"
namespace rtc_client::ui {
class RoomVideoBridge final {
 public:
  void Refresh(Workspace& view, const frontend::FrontendSnapshot& state,
               const std::function<bool(RenderScene)>& submit);
  void Suspend(Workspace& view, std::uint64_t generation);

 private:
  struct SourceKey {
    QString uid;
    std::uint32_t source = 0;
  };
  std::array<SourceKey, 4> source_keys_{};
  std::optional<RenderScene> scene_;
  std::uint64_t frontend_generation_ = 0;
  std::uint64_t revision_ = 0;
  std::uint32_t traced_views_ = 0;
  bool suspended_ = false;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_ROOM_VIDEO_BRIDGE_H_
