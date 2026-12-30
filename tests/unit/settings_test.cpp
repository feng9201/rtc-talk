// Copyright (c) 2026 rtc-rk-win contributors.
/** @file settings_test.cpp
 *  @brief Strict schema and real atomic file persistence regression tests.
 */
#include "rtc_client/engine/settings.h"

#include <sys/stat.h>
#include <unistd.h>

#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#include "test.h"

namespace eng = rtc_client::engine;

int main() {
  return TestMain([] {
    const std::string valid =
        R"({"schema_version":1,"endpoint":"wss://example.com/talk/v1/ws"})";
    const auto decoded = eng::DecodeSettings(valid);
    CHECK(decoded.options);
    CHECK(decoded.options->control.action_timeout.count() == 8000);
    CHECK(!decoded.options->development_allow_ws);
    CHECK(decoded.options->media_preference ==
          rtc_client::application::MediaPreference::kAuto);
    for (const std::string mode : {"auto", "sfu", "p2p"}) {
      const auto configured =
          eng::DecodeSettings(valid.substr(0, valid.size() - 1) +
                              ",\"media_mode\":\"" + mode + "\"}");
      CHECK(configured.options);
      CHECK(configured.options->media_preference ==
            (mode == "sfu" ? rtc_client::application::MediaPreference::kSfu
                           : rtc_client::application::MediaPreference::kAuto));
      const auto encoded = eng::EncodeSettings(*configured.options);
      CHECK(encoded);
      CHECK(eng::DecodeSettings(*encoded).options->media_preference ==
            configured.options->media_preference);
    }
    auto removed_mode = *decoded.options;
    removed_mode.media_preference =
        rtc_client::application::MediaPreference::kP2p;
    CHECK(!rtc_client::application::SupportedMediaPreference(
        removed_mode.media_preference));
    CHECK(!eng::EncodeSettings(removed_mode));
    const auto audio = eng::DecodeSettings(
        valid.substr(0, valid.size() - 1) +
        R"(,"audio_receive":{"device_identity":"explicit-output","channels":2,"gain":0.25}})");
    CHECK(audio.options && audio.options->audio_receive);
    auto capture_options = *audio.options;
    capture_options.audio_capture =
        rtc_client::media::CaptureProfile{"hw:CARD=rockchipes83111,DEV=0", 1};
    const auto capture_json = eng::EncodeSettings(capture_options);
    CHECK(capture_json);
    const auto capture_decoded = eng::DecodeSettings(*capture_json);
    CHECK(capture_decoded.options && capture_decoded.options->audio_capture);
    CHECK(capture_decoded.options->audio_capture->identity ==
          capture_options.audio_capture->identity);
    capture_options.audio_receive.reset();
    CHECK(!eng::EncodeSettings(capture_options));
    CHECK(
        !eng::DecodeSettings(
             valid.substr(0, valid.size() - 1) +
             R"(,"audio_capture":{"device_identity":"hw:CARD=rockchipes83111,DEV=0"}})")
             .options);

    CHECK(audio.options->audio_receive->identity == "explicit-output");
    auto video_options = *audio.options;
    video_options.video_receive =
        rtc_client::WaylandCanvas{1920, 1080, "/run/wayland-0"};
    const auto video_encoded = eng::EncodeSettings(video_options);
    CHECK(video_encoded &&
          eng::DecodeSettings(*video_encoded).options->video_receive->width ==
              1920);
    auto no_audio = *decoded.options;
    no_audio.video_receive = video_options.video_receive;
    CHECK(!eng::EncodeSettings(no_audio));
    video_options.video_receive->socket = "relative";
    CHECK(!eng::EncodeSettings(video_options));

    for (const std::string invalid :
         {R"({"device_identity":"default"})",
          R"({"device_identity":"explicit-output","channels":1})",
          R"({"device_identity":"explicit-output","gain":1.1})",
          R"({"device_identity":"explicit-output","gain":false})",
          R"({"device_identity":"explicit-output","unknown":true})",
          R"({"device_identity":"a","device_identity":"b"})"}) {
      CHECK(!eng::DecodeSettings(valid.substr(0, valid.size() - 1) +
                                 ",\"audio_receive\":" + invalid + "}")
                 .options);
    }
    CHECK(eng::DecodeSettings("{}").error == eng::SettingsError::kVersion);
    CHECK(eng::DecodeSettings("[]").error == eng::SettingsError::kSyntax);
    CHECK(eng::DecodeSettings(valid + "garbage").error ==
          eng::SettingsError::kSyntax);
    CHECK(eng::DecodeSettings(std::string(16385, ' ')).error ==
          eng::SettingsError::kTooLarge);
    for (const std::string addition :
         {R"(,"command_capacity":0)", R"(,"result_capacity":4097)",
          R"(,"tick_ms":true)", R"(,"action_timeout_ms":-1)",
          R"(,"shutdown_timeout_ms":18446744073709551615)",
          R"(,"ca_file":null)", R"(,"media_mode":null)",
          R"(,"media_mode":"unknown")", R"(,"media_mode":"SFU")"}) {
      CHECK(eng::DecodeSettings(valid.substr(0, valid.size() - 1) + addition +
                                "}")
                .error == eng::SettingsError::kInvalidValue);
    }
    for (const std::string addition :
         {R"(,"token":"secret")", R"(,"development_allow_ws":true)",
          R"(,"verify_tls":false)"}) {
      CHECK(eng::DecodeSettings(valid.substr(0, valid.size() - 1) + addition +
                                "}")
                .error == eng::SettingsError::kUnknownField);
    }
    CHECK(
        eng::DecodeSettings(
            R"({"schema_version":1,"endpoint":"wss://a/ws","endpoint":"wss://b/ws"})")
            .error == eng::SettingsError::kSyntax);
    CHECK(eng::DecodeSettings(
              R"({"schema_version":1,"endpoint":"ws://example.com/ws"})")
              .error == eng::SettingsError::kInvalidValue);
    const auto development = eng::DecodeSettings(
        R"({"schema_version":1,"endpoint":"ws://example.com/talk/v1/ws"})",
        eng::SettingsPolicy::kDevelopmentPlaintext);
    CHECK(development.options && development.options->development_allow_ws);
    CHECK(
        !eng::DecodeSettings(
             R"({"schema_version":1,"endpoint":"ws://example.com/talk/v1/ws"})")
             .options);

    char directory[] = "/tmp/rtc-settings-test-XXXXXX";
    CHECK(mkdtemp(directory) != nullptr);
    const std::string filename = std::string(directory) + "/settings.json";
    auto options = *decoded.options;
    options.media_preference = rtc_client::application::MediaPreference::kSfu;
    CHECK(eng::SaveSettings(filename, options) == eng::SettingsError::kNone);
    CHECK(eng::LoadSettings(filename).options->media_preference ==
          options.media_preference);
    struct stat info {};
    CHECK(stat(filename.c_str(), &info) == 0);
    CHECK((info.st_mode & 0777) == 0600);
    CHECK(eng::LoadSettings(filename).options->endpoint == options.endpoint);
    CHECK(eng::SaveSettings(filename, *audio.options) ==
          eng::SettingsError::kNone);
    CHECK(eng::LoadSettings(filename).options->audio_receive->gain == 0.25);
    CHECK(eng::SaveSettings(filename, options) == eng::SettingsError::kNone);
    const auto link = std::string(directory) + "/symlink";
    CHECK(symlink(filename.c_str(), link.c_str()) == 0);
    CHECK(eng::LoadSettings(link).error == eng::SettingsError::kIo);
    CHECK(eng::SaveSettings(link, options) == eng::SettingsError::kIo);
    const auto fifo = std::string(directory) + "/fifo";
    CHECK(mkfifo(fifo.c_str(), 0600) == 0);
    CHECK(eng::LoadSettings(fifo).error == eng::SettingsError::kIo);
    CHECK(eng::SaveSettings(fifo, options) == eng::SettingsError::kIo);
    options.development_allow_ws = true;
    CHECK(eng::SaveSettings(filename, options) ==
          eng::SettingsError::kInvalidValue);
    options.development_allow_ws = false;
    options.ca_file = std::string(1, static_cast<char>(0xff));
    CHECK(eng::SaveSettings(filename, options) ==
          eng::SettingsError::kInvalidValue);
    options.ca_file = std::string(4096, '\x01');
    CHECK(eng::SaveSettings(filename, options) ==
          eng::SettingsError::kTooLarge);
    options.ca_file.clear();
    CHECK(eng::LoadSettings(filename).options->ca_file.empty());

    // Concurrent replacement must never expose truncated JSON to readers.
    std::thread writer([&] {
      for (int index = 0; index < 30; ++index) {
        CHECK(eng::SaveSettings(filename, options) ==
              eng::SettingsError::kNone);
      }
    });
    for (int index = 0; index < 100; ++index) {
      CHECK(eng::LoadSettings(filename).options.has_value());
    }
    writer.join();
    {
      std::ofstream stream(filename);
      stream << std::string(16385, 'x');
    }
    CHECK(eng::LoadSettings(filename).error == eng::SettingsError::kTooLarge);
    CHECK(unlink(link.c_str()) == 0);
    CHECK(unlink(fifo.c_str()) == 0);
    CHECK(unlink(filename.c_str()) == 0);
    CHECK(rmdir(directory) == 0);
    CHECK(eng::LoadSettings(filename).error == eng::SettingsError::kIo);
  });
}
