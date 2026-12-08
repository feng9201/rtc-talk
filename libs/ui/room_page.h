// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_page.h
 *  @brief Room page construction without session or media SDK ownership.
 */
#ifndef RTC_RK_CLIENT_UI_ROOM_PAGE_H_
#define RTC_RK_CLIENT_UI_ROOM_PAGE_H_
#include "workspace.h"
class QWidget;
namespace rtc_client::ui {
void BuildRoomPage(Workspace& view);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_ROOM_PAGE_H_
