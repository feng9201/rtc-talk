// Copyright (c) 2026 rtc-rk-win contributors.
/** @file playback_devices.cpp
 *  @brief Typed frontend projection of versioned media inventory.
 */
#include "rtc_client/frontend/playback_devices.h"
#include <memory>
#include "rtc_client/client_api.h"
namespace rtc_client::frontend {
PlaybackInventory ListPlaybackDevices() {
  auto inventory = std::make_unique<rtc_client_output_devices_v1>();
  inventory->struct_size = sizeof(*inventory);
  inventory->abi_version = RTC_CLIENT_ABI_V1;
  const auto status = rtc_client_v1_list_output_devices(inventory.get());
  if (status == RTC_CLIENT_UNSUPPORTED) {
    return {PlaybackInventoryError::kUnsupported, 0, {}};
  }
  if (status != RTC_CLIENT_OK) {
    return {PlaybackInventoryError::kBackend, 0, {}};
  }
  PlaybackInventory result;
  result.unavailable_entries = inventory->unavailable_entries;
  for (std::uint32_t index = 0; index < inventory->count; ++index) {
    result.devices.push_back(
        {inventory->devices[index].identity, inventory->devices[index].name});
  }
  return result;
}
}  // namespace rtc_client::frontend
