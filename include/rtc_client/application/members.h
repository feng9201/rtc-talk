// Copyright (c) 2026 rtc-rk-win contributors.
/** @file members.h
 *  @brief Bounded, non-protocol room presence data for frontends.
 */
#ifndef RTC_RK_CLIENT_APPLICATION_MEMBERS_H_
#define RTC_RK_CLIENT_APPLICATION_MEMBERS_H_
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>
namespace rtc_client::application {
inline constexpr std::size_t kMaxRoomMembers = 64;
struct RoomMember {
  std::string uid;
  std::string display;
  std::string role{};
  std::optional<bool> muted = std::nullopt, speaking = std::nullopt,
                      camera = std::nullopt, screen = std::nullopt;
  std::optional<double> audio_level = std::nullopt;
};
struct MembersSnapshot {
  std::uint64_t revision = 0;
  std::uint64_t generation = 0;
  bool ready = false;
  std::string talk_mode{};
  std::optional<bool> has_floor = std::nullopt;
  std::vector<RoomMember> members;
};
}  // namespace rtc_client::application
#endif  // RTC_RK_CLIENT_APPLICATION_MEMBERS_H_
