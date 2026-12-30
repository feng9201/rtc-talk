// Copyright (c) 2026 rtc-rk-win contributors.
/** @file connection_settings_test.cpp
 *  @brief Real persistence, advanced-field preservation and explicit WS policy.
 */
#include "rtc_client/frontend/connection_settings.h"
#include <sys/stat.h>
#include <unistd.h>
#include <array>
#include <cstdlib>
#include <string>
#include <thread>
#include "rtc_client/engine/settings.h"
#include "test.h"
namespace frontend = rtc_client::frontend;
namespace engine = rtc_client::engine;
int main() {
  return TestMain([] {
    char directory[] = "/tmp/rtc-config-edit-XXXXXX";
    CHECK(mkdtemp(directory));
    const std::string filename = std::string(directory) + "/client.json";
    auto options = engine::DecodeSettings(
        R"({"schema_version":1,"endpoint":"wss://example.com/talk/v1/ws","tick_ms":37,"command_capacity":3})");
    CHECK(options.options);
    CHECK(engine::SaveSettings(filename, *options.options) ==
          engine::SettingsError::kNone);
    auto with_capture = *options.options;
    with_capture.audio_receive =
        rtc_client::media::OutputProfile{"old-output", 2, 0.25};
    with_capture.audio_capture =
        rtc_client::media::CaptureProfile{"hw:CARD=rockchipes83111,DEV=0", 1};
    CHECK(engine::SaveSettings(filename, with_capture) ==
          engine::SettingsError::kNone);
    auto loaded = frontend::ReadConnectionSettings(filename, false);
    CHECK(loaded.error == frontend::ConfigurationError::kNone);
    CHECK(loaded.settings.capture_identity == "hw:CARD=rockchipes83111,DEV=0");
    loaded.settings.audio_receive = true;
    loaded.settings.output_identity = "explicit-output";
    loaded.settings.gain = 0.2535;
    loaded.settings.media_preference =
        rtc_client::application::MediaPreference::kSfu;
    CHECK(frontend::WriteConnectionSettings(filename, loaded.settings, false)
              .error == frontend::ConfigurationError::kNone);
    auto saved = engine::LoadSettings(filename);
    CHECK(saved.options && saved.options->tick_interval.count() == 37);
    CHECK(saved.options->audio_capture &&
          saved.options->audio_capture->identity ==
              "hw:CARD=rockchipes83111,DEV=0");
    CHECK(saved.options->media_preference ==
          rtc_client::application::MediaPreference::kSfu);
    CHECK(frontend::ReadConnectionSettings(filename, false)
              .settings.media_preference ==
          rtc_client::application::MediaPreference::kSfu);
    CHECK(saved.options->command_capacity == 3 &&
          saved.options->audio_receive->gain == 0.2535);
    loaded.settings.endpoint = "http://invalid";
    CHECK(frontend::WriteConnectionSettings(filename, loaded.settings, false)
              .error == frontend::ConfigurationError::kInvalid);
    CHECK(engine::LoadSettings(filename).options->endpoint ==
          saved.options->endpoint);
    loaded.settings.endpoint = "ws://example.com/talk/v1/ws";
    CHECK(frontend::WriteConnectionSettings(filename, loaded.settings, false)
              .error == frontend::ConfigurationError::kInvalid);
    CHECK(frontend::WriteConnectionSettings(filename, loaded.settings, true)
              .error == frontend::ConfigurationError::kNone);
    CHECK(!engine::LoadSettings(filename).options);
    CHECK(frontend::ReadConnectionSettings(filename, true).error ==
          frontend::ConfigurationError::kNone);
    const auto link = std::string(directory) + "/link.json";
    CHECK(symlink(filename.c_str(), link.c_str()) == 0);
    CHECK(
        frontend::WriteConnectionSettings(link, loaded.settings, true).error ==
        frontend::ConfigurationError::kRead);
    CHECK(frontend::WriteConnectionSettings(filename + ".missing",
                                            loaded.settings, true)
              .error == frontend::ConfigurationError::kRead);

    const auto created = filename + ".new";
    CHECK(frontend::CreateConnectionSettings(created, loaded.settings, false)
              .error == frontend::ConfigurationError::kInvalid);
    CHECK(access(created.c_str(), F_OK) != 0);
    CHECK(frontend::CreateConnectionSettings(created, loaded.settings, true)
              .error == frontend::ConfigurationError::kNone);
    struct stat info {};
    CHECK(stat(created.c_str(), &info) == 0 && (info.st_mode & 0777) == 0600);
    auto changed = loaded.settings;
    changed.ca_file = "/tmp/new-ca.pem";
    CHECK(frontend::CreateConnectionSettings(created, changed, true).error ==
          frontend::ConfigurationError::kExists);
    CHECK(frontend::ReadConnectionSettings(created, true)
              .settings.ca_file.empty());
    CHECK(frontend::CreateConnectionSettings(link, changed, true).error ==
          frontend::ConfigurationError::kExists);
    const auto raced = filename + ".race";
    std::array<frontend::ConfigurationError, 2> results{};
    std::thread first([&] {
      results[0] =
          frontend::CreateConnectionSettings(raced, loaded.settings, true)
              .error;
    });
    std::thread second([&] {
      results[1] =
          frontend::CreateConnectionSettings(raced, changed, true).error;
    });
    first.join();
    second.join();
    CHECK((results[0] == frontend::ConfigurationError::kNone &&
           results[1] == frontend::ConfigurationError::kExists) ||
          (results[1] == frontend::ConfigurationError::kNone &&
           results[0] == frontend::ConfigurationError::kExists));
    CHECK(frontend::ReadConnectionSettings(raced, true).error ==
          frontend::ConfigurationError::kNone);
    CHECK(unlink(created.c_str()) == 0);
    CHECK(unlink(raced.c_str()) == 0);
    CHECK(unlink(link.c_str()) == 0);
    CHECK(unlink(filename.c_str()) == 0);
    CHECK(rmdir(directory) == 0);
  });
}
