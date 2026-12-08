// Copyright (c) 2026 rtc-rk-win contributors.
/** @file playback_devices.h
 *  @brief Non-secret playback inventory; enumeration is worker-only.
 */
#ifndef RTC_RK_CLIENT_FRONTEND_PLAYBACK_DEVICES_H_
#define RTC_RK_CLIENT_FRONTEND_PLAYBACK_DEVICES_H_
#include <cstdint>
#include <string>
#include <vector>
namespace rtc_client::frontend {
struct PlaybackDevice {
  std::string identity;
  std::string name;
};
enum class PlaybackInventoryError { kNone, kUnsupported, kBackend };
struct PlaybackInventory {
  PlaybackInventoryError error = PlaybackInventoryError::kNone;
  std::uint32_t unavailable_entries = 0;
  std::vector<PlaybackDevice> devices;
};
PlaybackInventory ListPlaybackDevices();
}  // namespace rtc_client::frontend
#endif  // RTC_RK_CLIENT_FRONTEND_PLAYBACK_DEVICES_H_
