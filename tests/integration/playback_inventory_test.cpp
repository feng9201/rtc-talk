// Copyright (c) 2026 rtc-rk-win contributors.
/** @file playback_inventory_test.cpp
 *  @brief Explicit board inventory through product C ABI; no media starts.
 */
#include <cstdint>
#include <iostream>
#include <memory>
#include "rtc_client/client_api.h"
#include "test.h"
int main() {
  return TestMain([] {
    auto inventory = std::make_unique<rtc_client_output_devices_v1>();
    inventory->struct_size = sizeof(*inventory);
    inventory->abi_version = RTC_CLIENT_ABI_V1;
    CHECK(rtc_client_v1_list_output_devices(inventory.get()) == RTC_CLIENT_OK);
    CHECK(inventory->count <= RTC_CLIENT_OUTPUT_DEVICE_CAPACITY);
    std::cout << "devices=" << inventory->count
              << " unavailable=" << inventory->unavailable_entries << '\n';
    for (std::uint32_t index = 0; index < inventory->count; ++index) {
      std::cout << index << " identity=" << inventory->devices[index].identity
                << " name=" << inventory->devices[index].name << '\n';
    }
  });
}
