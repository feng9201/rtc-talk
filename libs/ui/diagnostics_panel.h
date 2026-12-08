// Copyright (c) 2026 rtc-rk-win contributors.
/** @file diagnostics_panel.h
 *  @brief Cached diagnostics and cancellable chooser, single export worker.
 */
#ifndef RTC_RK_CLIENT_UI_DIAGNOSTICS_PANEL_H_
#define RTC_RK_CLIENT_UI_DIAGNOSTICS_PANEL_H_
#include <memory>
#include "workspace.h"
#include "rtc_client/frontend/session_host.h"
namespace rtc_client::ui {
class DiagnosticsPanel final {
 public:
  DiagnosticsPanel(QWidget* owner, Workspace& view);
  ~DiagnosticsPanel();
  DiagnosticsPanel(const DiagnosticsPanel&) = delete;
  DiagnosticsPanel& operator=(const DiagnosticsPanel&) = delete;
  void Refresh(const frontend::FrontendSnapshot& state, bool closing);
  bool busy() const;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_DIAGNOSTICS_PANEL_H_
