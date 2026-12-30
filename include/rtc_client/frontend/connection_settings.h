// Copyright (c) 2026 rtc-rk-win contributors.
/** @file connection_settings.h
 *  @brief Non-secret configuration editing port; call on a configuration
 * worker.
 */
#ifndef RTC_RK_CLIENT_FRONTEND_CONNECTION_SETTINGS_H_
#define RTC_RK_CLIENT_FRONTEND_CONNECTION_SETTINGS_H_
#include <string>
#include "rtc_client/application/media_mode.h"
namespace rtc_client::frontend {
struct ConnectionSettings {
  std::string endpoint;
  application::MediaPreference media_preference =
      application::MediaPreference::kAuto;
  std::string ca_file;
  bool audio_receive = false;
  std::string output_identity;
  std::string capture_identity;
  double gain = 0.25;
};
enum class ConfigurationError { kNone, kRead, kInvalid, kWrite, kExists };
struct ConfigurationResult {
  ConfigurationError error = ConfigurationError::kNone;
  ConnectionSettings settings;
};
ConfigurationResult ReadConnectionSettings(const std::string& filename,
                                           bool allow_plaintext);
/** Updates an existing file, preserving advanced settings. No session actions.
 * kWrite may indicate uncertain durability after rename. Re-read before retry.
 */
ConfigurationResult WriteConnectionSettings(const std::string& filename,
                                            const ConnectionSettings& settings,
                                            bool allow_plaintext);
/** Creates a new configuration using standard advanced defaults; never
 * replaces. */
ConfigurationResult CreateConnectionSettings(const std::string& filename,
                                             const ConnectionSettings& settings,
                                             bool allow_plaintext);
}  // namespace rtc_client::frontend
#endif  // RTC_RK_CLIENT_FRONTEND_CONNECTION_SETTINGS_H_
