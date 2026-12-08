// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_presence.h
 *  @brief Actual room presence rendered using Windows member/tile appearance.
 */
#ifndef RTC_RK_CLIENT_UI_ROOM_PRESENCE_H_
#define RTC_RK_CLIENT_UI_ROOM_PRESENCE_H_
#include <vector>
#include "video_viewport.h"
#include "workspace.h"
#include "rtc_client/application/members.h"
#include "rtc_client/client_api.h"
namespace rtc_client::ui {
std::vector<VideoViewport*> RoomVideoTiles(const Workspace& view);
void SyncRoomSources(Workspace& view, const std::vector<QString>& sharing_uids);
void ArrangeRoomStage(Workspace& view, QString sharing_uid,
                      std::uint64_t generation);
void UpdateMediaMode(Workspace& view, const rtc_client_media_mode_v1& state);
void UpdateRoomPresence(Workspace& view,
                        const application::MembersSnapshot& state);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_ROOM_PRESENCE_H_
