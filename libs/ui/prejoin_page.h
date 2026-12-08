// Copyright (c) 2026 rtc-rk-win contributors.
/** @file prejoin_page.h
 *  @brief HTML V1.1 prejoin view on the existing frontend/settings ports.
 */
#ifndef RTC_RK_CLIENT_UI_PREJOIN_PAGE_H_
#define RTC_RK_CLIENT_UI_PREJOIN_PAGE_H_
#include "workspace.h"
class QCommandLineParser;
class QWidget;
namespace rtc_client::ui {
void BuildPrejoinPage(Workspace& view, QWidget* owner,
                      const QCommandLineParser& arguments);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_PREJOIN_PAGE_H_
