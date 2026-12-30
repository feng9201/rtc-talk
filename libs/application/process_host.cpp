// Copyright (c) 2026 rtc-rk-win contributors.
/** @file process_host.cpp
 *  @brief Owns startup, identity, logging and the normal-thread event loop.
 */
#include "rtc_client/application/process_host.h"

#include <poll.h>

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <optional>
#include <set>
#include <string>

#include <nlohmann/json.hpp>

#include "rtc_client/client_gateway/session_runtime.h"
#include "rtc_client/engine/settings.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/logging/logger.h"
#include "rtc_client/platform/termination.h"

namespace rtc_client::application {
namespace {
namespace gateway = client_gateway;

struct Arguments {
  std::string config;
  std::string uid;
  std::string room;
  std::string display = "RK";
  std::string log = "logs/rtc-talk.log";
  bool development_auth = false;
  bool allow_plaintext = false;
};

std::optional<Arguments> Parse(int argc, char** argv) {
  Arguments arguments;
  std::set<std::string> seen;
  if (argc < 2 || argc > 24) {
    return std::nullopt;
  }
  for (int index = 1; index < argc; ++index) {
    const std::string key = argv[index];
    if (!seen.insert(key).second) {
      return std::nullopt;
    }
    if (key == "--development-auth") {
      arguments.development_auth = true;
    } else if (key == "--allow-insecure-development") {
      arguments.allow_plaintext = true;
    } else {
      if (index + 1 == argc) {
        return std::nullopt;
      }
      const std::string value = argv[++index];
      if (value.empty()) {
        return std::nullopt;
      }
      if (key == "--config") {
        arguments.config = value;
      } else if (key == "--uid") {
        arguments.uid = value;
      } else if (key == "--room") {
        arguments.room = value;
      } else if (key == "--display") {
        arguments.display = value;
      } else if (key == "--log") {
        arguments.log = value;
      } else {
        return std::nullopt;
      }
    }
  }
  if (arguments.config.empty() || arguments.uid.empty() ||
      arguments.uid.size() > 64 || arguments.room.empty() ||
      arguments.room.size() > 64 || arguments.display.size() > 64 ||
      !arguments.development_auth) {
    return std::nullopt;
  }
  return arguments;
}

const char* Phase(gateway::RuntimePhase phase) {
  switch (phase) {
    case gateway::RuntimePhase::kIdle:
      return "idle";
    case gateway::RuntimePhase::kConnecting:
      return "connecting";
    case gateway::RuntimePhase::kJoining:
      return "joining";
    case gateway::RuntimePhase::kRunning:
      return "joined";
    case gateway::RuntimePhase::kStopping:
      return "stopping";
    case gateway::RuntimePhase::kStopped:
      return "stopped";
    case gateway::RuntimePhase::kFailed:
      return "failed";
  }
  return "failed";
}

void Report(gateway::RuntimeStatus status) {
  const auto fields = nlohmann::json{{"state", Phase(status.phase)},
                                     {"code", status.error},
                                     {"cleanup_code", status.cleanup_error},
                                     {"ok", status.transport_closed}};
  logging::Emit(logging::Level::kInfo, "application.state", fields);
  // Fixed labels/numbers only. Never report input/identity/exception contents.
  std::cout << "state=" << Phase(status.phase) << " error=" << status.error
            << " cleanup=" << status.cleanup_error
            << " transport_closed=" << status.transport_closed << '\n'
            << std::flush;
}

std::string Encode(const engine::SessionEngineOptions& options) {
  nlohmann::json object{
      {"schema_version", 1},
      {"endpoint", options.endpoint},
      {"ca_file", options.ca_file},
      {"command_capacity", options.command_capacity},
      {"result_capacity", options.control.result_capacity},
      {"tick_ms", options.tick_interval.count()},
      {"action_timeout_ms", options.control.action_timeout.count()},
      {"shutdown_timeout_ms", options.control.shutdown_timeout.count()}};
  if (options.audio_receive) {
    object["audio_receive"] = {
        {"device_identity", options.audio_receive->identity},
        {"channels", options.audio_receive->channels},
        {"gain", options.audio_receive->gain}};
  }
  return object.dump();
}

int Run(const Arguments& arguments) {
  // Order is deliberate: signal mask precedes ALL workers; destructors stop
  // Engine before curl/logging, and restore the mask last.
  auto signals = platform::TerminationSource::Create();
  if (!signals) {
    std::fputs("rtc-talk: signal initialization failed\n", stderr);
    return 6;
  }
  auto identity_provider = identity::DevelopmentIdentity::Create();
  if (!identity_provider) {
    std::fputs("rtc-talk: HTTP identity runtime unavailable\n", stderr);
    return 6;
  }
  logging::Runtime log(arguments.log);
  if (!log.healthy()) {
    return 6;
  }
  const auto settings = engine::LoadSettings(
      arguments.config, arguments.allow_plaintext
                            ? engine::SettingsPolicy::kDevelopmentPlaintext
                            : engine::SettingsPolicy::kProduction);
  if (!settings.options) {
    std::fprintf(stderr, "rtc-talk: configuration failed code=%d\n",
                 static_cast<int>(settings.error));
    logging::Emit(logging::Level::kError, "application.configuration",
                  {{"code", static_cast<int>(settings.error)}});
    return 3;
  }
  std::cout << "scope="
            << (settings.options->audio_receive ? "audio-receive-only"
                                                : "session-control-only")
            << " auth=development\n"
            << std::flush;
  bool identity_signal_error = false;
  auto authenticated = identity_provider->Fetch(
      settings.options->endpoint, settings.options->ca_file, arguments.uid,
      arguments.room, arguments.allow_plaintext, [&] {
        const auto state = signals->Poll();
        identity_signal_error = state == platform::TerminationState::kError;
        return state != platform::TerminationState::kNone;
      });
  if (!authenticated.credential) {
    logging::Emit(logging::Level::kWarning, "application.identity",
                  {{"code", static_cast<int>(authenticated.error)}});
    if (authenticated.error != identity::IdentityError::kCancelled) {
      std::fprintf(stderr,
                   "rtc-talk: development authentication failed code=%d\n",
                   static_cast<int>(authenticated.error));
    }
    return !identity_signal_error &&
                   authenticated.error == identity::IdentityError::kCancelled
               ? 0
               : 4;
  }
  auto runtime = gateway::SessionRuntime::Create(
      Encode(*settings.options), arguments.room, arguments.display,
      arguments.allow_plaintext);
  if (runtime)
    runtime->GuardProcessRelease(settings.options->control.shutdown_timeout +
                                 std::chrono::seconds(3));
  if (!runtime || !runtime->Start(*authenticated.credential)) {
    std::fputs("rtc-talk: client initialization failed\n", stderr);
    return 6;
  }
  authenticated.credential.reset();
  auto previous = runtime->status().phase;
  auto next_audio_report = std::chrono::steady_clock::now();
  Report(runtime->status());
  bool signal_error = false;
  while (!runtime->finished()) {
    const auto termination = signals->Poll();
    if (termination != platform::TerminationState::kNone) {
      signal_error =
          signal_error || termination == platform::TerminationState::kError;
      runtime->RequestStop();
    }
    runtime->Tick();
    if (settings.options->audio_receive &&
        std::chrono::steady_clock::now() >= next_audio_report) {
      const auto audio = runtime->audio_status();
      const auto statistics = runtime->audio_statistics();
      std::cout << "audio_stats generation=" << statistics.generation
                << " sample=" << statistics.sample_id
                << " available=" << statistics.available
                << " streams=" << statistics.streams
                << " packets=" << statistics.packets
                << " bytes=" << statistics.bytes << " lost=" << statistics.lost
                << " max_jitter_seconds=" << statistics.max_jitter_seconds
                << '\n';
      std::cout << "audio enabled=" << audio.enabled
                << " closed=" << audio.resources_closed
                << " error=" << audio.error << " answers=" << audio.answers
                << " tracks=" << audio.audio_tracks
                << " channels=" << audio.configured_channels
                << " connected=" << audio.connected
                << " playing=" << audio.playing
                << " recording=" << audio.recording << '\n'
                << std::flush;
      next_audio_report =
          std::chrono::steady_clock::now() + std::chrono::seconds(1);
    }
    if (runtime->status().phase != previous) {
      previous = runtime->status().phase;
      Report(runtime->status());
    }
    if (!runtime->finished()) {
      pollfd descriptor{signals->native_handle(), POLLIN, 0};
      if (poll(&descriptor, 1, 10) < 0 && errno != EINTR) {
        signal_error = true;
        runtime->RequestStop();
      }
    }
  }
  return !signal_error &&
                 runtime->status().phase == gateway::RuntimePhase::kStopped
             ? 0
             : 5;
}
}  // namespace

int RunClientProcess(int argc, char** argv) noexcept {
  try {
    if (argc == 2 && std::string(argv[1]) == "--help") {
      std::puts(
          "rtc-talk --config FILE --uid UID --room ROOM --development-auth\n"
          "  [--display NAME] [--log FILE] [--allow-insecure-development]\n"
          "Session control only; audio/video and UI are not yet available.");
      return 0;
    }
    const auto arguments = Parse(argc, argv);
    if (!arguments) {
      std::fputs("rtc-talk: invalid arguments; use --help\n", stderr);
      return 2;
    }
    return Run(*arguments);
  } catch (...) {
    std::fputs("rtc-talk: internal failure\n", stderr);
    return 6;
  }
}

}  // namespace rtc_client::application
