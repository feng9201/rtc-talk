// Copyright (c) 2026 rtc-rk-win contributors.
/** @file capture_projection.h
 *  @brief Local capture facts, explicitly separate from microphone publication.
 */
#ifndef RTC_RK_CLIENT_UI_CAPTURE_PROJECTION_H_
#define RTC_RK_CLIENT_UI_CAPTURE_PROJECTION_H_
#include <QString>
#include "workspace.h"
#include "rtc_client/frontend/session_host.h"
namespace rtc_client::ui {
QString CaptureDeviceLabel(const Workspace& view,
                           const frontend::FrontendSnapshot& state);
QString CaptureSummary(const frontend::FrontendSnapshot& state);
void UpdateCapture(Workspace& view, const frontend::FrontendSnapshot& state);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_CAPTURE_PROJECTION_H_
