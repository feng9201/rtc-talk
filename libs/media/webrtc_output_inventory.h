// Copyright (c) 2026 rtc-rk-win contributors.
/** @file webrtc_output_inventory.h
 *  @brief Shared private ADM inventory; enumeration does not start playout.
 */
#ifndef RTC_RK_CLIENT_MEDIA_WEBRTC_OUTPUT_INVENTORY_H_
#define RTC_RK_CLIENT_MEDIA_WEBRTC_OUTPUT_INVENTORY_H_
#include <cstdint>
#include <vector>
#include "api/audio/audio_device.h"
#include "rtc_client/media/receiver.h"
namespace rtc_client::media {
struct DeviceEntry {
  std::uint16_t sdk_index;
  OutputDevice device;
};
struct Inventory {
  ReceiveError error = ReceiveError::kNone;
  std::vector<DeviceEntry> entries;
  std::uint32_t unavailable = 0;
};

inline Inventory Enumerate(webrtc::AudioDeviceModule& device) {
  Inventory output;
  try {
    const int count = device.PlayoutDevices();
    if (count < 0 || count > 256) {
      return {ReceiveError::kDevice, {}};
    }
    for (int index = 0; index < count; ++index) {
      char name[webrtc::kAdmMaxDeviceNameSize]{};
      char guid[webrtc::kAdmMaxGuidSize]{};
      if (device.PlayoutDeviceName(static_cast<std::uint16_t>(index), name,
                                   guid) != 0) {
        ++output.unavailable;
        continue;  // ALSA hint enumeration can have holes/hot-unplugged items.
      }
      output.entries.push_back(
          {static_cast<std::uint16_t>(index), {*guid ? guid : name, name}});
    }
  } catch (...) {
    return {ReceiveError::kInternal, {}};
  }
  return output;
}

}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_WEBRTC_OUTPUT_INVENTORY_H_
