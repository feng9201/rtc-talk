// Copyright (c) 2026 rtc-rk-win contributors.
/** @file settings.h
 *  @brief Versioned non-secret session settings and strict bounded decoding.
 */
#ifndef RTC_RK_CLIENT_ENGINE_SETTINGS_H_
#define RTC_RK_CLIENT_ENGINE_SETTINGS_H_

#include <optional>
#include <string>
#include <string_view>

#include "rtc_client/engine/session_engine.h"

namespace rtc_client::engine {

enum class SettingsError {
  kNone,
  kIo,
  kTooLarge,
  kSyntax,
  kVersion,
  kUnknownField,
  kInvalidValue,
  kAlreadyExists
};

struct SettingsResult {
  std::optional<SessionEngineOptions> options;
  SettingsError error = SettingsError::kNone;
};

enum class SettingsPolicy { kProduction, kDevelopmentPlaintext };

/**
 * Strict schema v1, at most 16 KiB. Never contains credentials, room membership
 * or a plaintext/TLS bypass setting. No input text is returned in errors.
 */
SettingsResult DecodeSettings(
    std::string_view text, SettingsPolicy policy = SettingsPolicy::kProduction);
SettingsResult LoadSettings(
    const std::string& filename,
    SettingsPolicy policy = SettingsPolicy::kProduction);
/** Validated non-secret serialization, including explicit development policy.
 */
std::optional<std::string> EncodeSettings(
    const SessionEngineOptions& options,
    SettingsPolicy policy = SettingsPolicy::kProduction);

/**
 * Atomically replaces a regular file in an existing trusted directory.
 * Writes mode 0600, synchronizes file and directory. kIo after rename means
 * durability is uncertain; the new complete file may already be visible.
 * Call only from a non-realtime configuration thread, never the Engine runner.
 */
SettingsError SaveSettings(const std::string& filename,
                           const SessionEngineOptions& options,
                           SettingsPolicy policy = SettingsPolicy::kProduction);

/** Publishes a complete new file atomically, never overwriting any entry. */
SettingsError CreateSettings(
    const std::string& filename, const SessionEngineOptions& options,
    SettingsPolicy policy = SettingsPolicy::kProduction);

}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_SETTINGS_H_
