// Copyright (c) 2026 rtc-rk-win contributors.
/** @file member_row.h
 *  @brief Read-only Windows member card with authoritative media facts.
 */
#ifndef RTC_RK_CLIENT_UI_MEMBER_ROW_H_
#define RTC_RK_CLIENT_UI_MEMBER_ROW_H_
#include <QFrame>
#include "rtc_client/application/members.h"
namespace rtc_client::ui {
QFrame* CreateMemberRow(QWidget* parent);
void UpdateMemberRow(QFrame* row, const application::RoomMember& member,
                     bool self);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_MEMBER_ROW_H_
