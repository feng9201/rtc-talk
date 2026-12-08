// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file notifications.h
 * @brief Room notification interpretation for explicit leave transitions.
 */

#ifndef RTC_RK_CLIENT_DOMAIN_NOTIFICATIONS_H_
#define RTC_RK_CLIENT_DOMAIN_NOTIFICATIONS_H_
#include <string_view>

#include "rtc_client/domain/session.h"

namespace rtc_client {
// Server RoomManager emits room.closed(empty) to the last departing member
// BEFORE the room.leave response. This is not a kick or authorization failure.
inline bool ExpectedRoomClosed(SessionState state,
                               std::string_view reason) noexcept {
  return state == SessionState::kLeaving && reason == "empty";
}
}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_DOMAIN_NOTIFICATIONS_H_
