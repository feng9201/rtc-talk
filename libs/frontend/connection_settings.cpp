// Copyright (c) 2026 rtc-rk-win contributors.
/** @file connection_settings.cpp
 *  @brief Adapts strict settings IO to the editable frontend contract.
 */
#include "rtc_client/frontend/connection_settings.h"
#include "rtc_client/engine/settings.h"
namespace rtc_client::frontend {
namespace {
engine::SettingsPolicy Policy(bool plaintext) {
  return plaintext ? engine::SettingsPolicy::kDevelopmentPlaintext
                   : engine::SettingsPolicy::kProduction;
}
ConnectionSettings Project(const engine::SessionEngineOptions& options) {
  ConnectionSettings result;
  result.endpoint = options.endpoint;
  result.media_preference = options.media_preference;
  result.ca_file = options.ca_file;
  result.audio_receive = options.audio_receive.has_value();
  if (options.audio_capture)
    result.capture_identity = options.audio_capture->identity;
  if (options.audio_receive) {
    result.output_identity = options.audio_receive->identity;
    result.gain = options.audio_receive->gain;
  }
  return result;
}
void Apply(engine::SessionEngineOptions& options,
           const ConnectionSettings& settings) {
  options.endpoint = settings.endpoint;
  options.media_preference = settings.media_preference;
  options.ca_file = settings.ca_file;
  options.audio_receive.reset();
  options.audio_capture.reset();
  if (settings.audio_receive && !settings.capture_identity.empty())
    options.audio_capture = media::CaptureProfile{settings.capture_identity, 1};
  if (settings.audio_receive) {
    options.audio_receive =
        media::OutputProfile{settings.output_identity, 2, settings.gain};
  }
}
}  // namespace
ConfigurationResult ReadConnectionSettings(const std::string& filename,
                                           bool allow_plaintext) {
  const auto loaded = engine::LoadSettings(filename, Policy(allow_plaintext));
  if (!loaded.options) {
    return {ConfigurationError::kRead, {}};
  }
  return {ConfigurationError::kNone, Project(*loaded.options)};
}
ConfigurationResult WriteConnectionSettings(const std::string& filename,
                                            const ConnectionSettings& settings,
                                            bool allow_plaintext) {
  auto loaded = engine::LoadSettings(filename, Policy(allow_plaintext));
  if (!loaded.options) {
    return {ConfigurationError::kRead, {}};
  }
  auto& options = *loaded.options;
  Apply(options, settings);
  if (!engine::EncodeSettings(options, Policy(allow_plaintext))) {
    return {ConfigurationError::kInvalid, {}};
  }
  if (engine::SaveSettings(filename, options, Policy(allow_plaintext)) !=
      engine::SettingsError::kNone) {
    return {ConfigurationError::kWrite, {}};
  }
  return {ConfigurationError::kNone, Project(options)};
}
ConfigurationResult CreateConnectionSettings(const std::string& filename,
                                             const ConnectionSettings& settings,
                                             bool allow_plaintext) {
  engine::SessionEngineOptions options;
  Apply(options, settings);
  if (!engine::EncodeSettings(options, Policy(allow_plaintext))) {
    return {ConfigurationError::kInvalid, {}};
  }
  const auto result =
      engine::CreateSettings(filename, options, Policy(allow_plaintext));
  if (result == engine::SettingsError::kAlreadyExists) {
    return {ConfigurationError::kExists, {}};
  }
  if (result != engine::SettingsError::kNone) {
    return {ConfigurationError::kWrite, {}};
  }
  return {ConfigurationError::kNone, Project(options)};
}
}  // namespace rtc_client::frontend
