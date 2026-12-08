// Copyright (c) 2026 rtc-rk-win contributors.
/** @file window.h
 *  @brief Qt view composition; all session operations go through frontend host.
 */
#ifndef RTC_RK_CLIENT_UI_WINDOW_H_
#define RTC_RK_CLIENT_UI_WINDOW_H_
#include <QCommandLineParser>
#include <QWidget>
#include <memory>
#include "rtc_client/frontend/session_host.h"
#include "rtc_client/platform/termination.h"
namespace rtc_client::ui {
std::unique_ptr<QWidget> CreateClientWindow(
    frontend::FrontendSession& session,
    platform::TerminationSource& termination,
    const QCommandLineParser& arguments);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_WINDOW_H_
