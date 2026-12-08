// Copyright (c) 2026 rtc-rk-win contributors.
/** @file connection_editor.h
 *  @brief Single-flight nonblocking configuration page coordinator.
 */
#ifndef RTC_RK_CLIENT_UI_CONNECTION_EDITOR_H_
#define RTC_RK_CLIENT_UI_CONNECTION_EDITOR_H_
#include <QString>
#include <future>
#include <memory>
#include "workspace.h"
#include "rtc_client/frontend/connection_settings.h"
class QWidget;
namespace rtc_client::ui {
class PlaybackSelector;
class ConnectionEditor final {
 public:
  ConnectionEditor(QWidget* owner, Workspace& view, bool allow_plaintext);
  ~ConnectionEditor();
  ConnectionEditor(const ConnectionEditor&) = delete;
  ConnectionEditor& operator=(const ConnectionEditor&) = delete;
  void Poll();
  void SetSessionActive(bool active);
  bool busy() const;
  bool dirty() const { return dirty_; }

 private:
  void Submit(bool load);
  void NewDraft();
  void Browse(QWidget* owner);
  void Update();
  Workspace& view_;
  std::unique_ptr<PlaybackSelector> playback_;
  const bool plaintext_;
  std::future<frontend::ConfigurationResult> future_;
  QString loaded_file_;
  double loaded_gain_ = 0.25;
  int displayed_gain_ = 25;
  bool startup_inventory_pending_ = false;
  bool creating_ = false;
  bool loading_ = false;
  bool dirty_ = false;
  bool updating_ = false;
  bool active_ = false;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_CONNECTION_EDITOR_H_
