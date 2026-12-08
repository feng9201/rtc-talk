// Copyright (c) 2026 rtc-rk-win contributors.
/** @file media_mode.cpp
 *  @brief One build capability source shared by API, frontend and GUI.
 */
#include "rtc_client/application/media_mode.h"
namespace rtc_client::application {
bool P2pReceiveAvailable() noexcept {
#if defined(RTC_P2P_RECEIVE_AVAILABLE)
  return true;
#else
  return false;
#endif
}
}  // namespace rtc_client::application
