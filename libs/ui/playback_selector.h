// Copyright (c) 2026 rtc-rk-win contributors.
/** @file playback_selector.h
 *  @brief Explicit inventory refresh and identity-preserving selection.
 */
#ifndef RTC_RK_CLIENT_UI_PLAYBACK_SELECTOR_H_
#define RTC_RK_CLIENT_UI_PLAYBACK_SELECTOR_H_
#include <functional>
#include <future>
#include "workspace.h"
#include "rtc_client/frontend/playback_devices.h"
class QWidget;
namespace rtc_client::ui {
class PlaybackSelector final {
 public:
  using InventoryProvider = std::function<frontend::PlaybackInventory()>;
  PlaybackSelector(QWidget* owner, Workspace& view,
                   InventoryProvider provider = frontend::ListPlaybackDevices);
  PlaybackSelector(const PlaybackSelector&) = delete;
  PlaybackSelector& operator=(const PlaybackSelector&) = delete;
  void Poll();
  void SetEnabled(bool refresh, bool select);
  bool busy() const { return future_.valid(); }

 private:
  void Refresh();
  void Synchronize();
  Workspace& view_;
  InventoryProvider provider_;
  std::future<frontend::PlaybackInventory> future_;
  bool refresh_enabled_ = false;
  bool select_enabled_ = false;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_PLAYBACK_SELECTOR_H_
