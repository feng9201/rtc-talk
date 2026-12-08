// Copyright (c) 2026 rtc-rk-win contributors.
/** @file device_settings.h
 *  @brief Formal device dialog projecting the existing configuration/session.
 */
#ifndef RTC_RK_CLIENT_UI_DEVICE_SETTINGS_H_
#define RTC_RK_CLIENT_UI_DEVICE_SETTINGS_H_
#include <memory>
#include "workspace.h"
#include "rtc_client/frontend/session_host.h"
namespace rtc_client::ui {
class DeviceSettings final {
 public:
  DeviceSettings(QWidget* owner, Workspace& view);
  ~DeviceSettings();
  DeviceSettings(const DeviceSettings&) = delete;
  DeviceSettings& operator=(const DeviceSettings&) = delete;
  void Refresh(const frontend::FrontendSnapshot& state, bool closing,
               bool dirty);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_DEVICE_SETTINGS_H_
