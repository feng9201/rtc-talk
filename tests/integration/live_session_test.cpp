// Copyright (c) 2026 rtc-rk-win contributors.
/** @file live_session_test.cpp
 *  @brief Explicit live-service test harness using only the product Engine API.
 */

#include "rtc_client/engine/session_engine.h"

#include <poll.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <future>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>

#include "rtc_client/application/credentials.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/media/receiver.h"

namespace app = rtc_client::application;
namespace eng = rtc_client::engine;
using Clock = std::chrono::steady_clock;
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;

namespace {
/** Test-only provider. Token arrives on stdin, never in argv or a report. */
class Credentials final : public app::TokenProvider {
 public:
  Credentials(std::string endpoint, std::string token)
      : endpoint_(std::move(endpoint)), token_(std::move(token)) {}
  std::optional<std::string> CachedToken(
      const std::string& endpoint) const override {
    return endpoint == endpoint_ ? std::optional<std::string>{token_}
                                 : std::nullopt;
  }

 private:
  const std::string endpoint_;
  const std::string token_;
};

std::optional<std::string> ReadToken() {
  if (isatty(STDIN_FILENO)) {
    return std::nullopt;
  }
  std::string token;
  const auto deadline = Clock::now() + 2s;
  for (;;) {
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline -
                                                              Clock::now());
    if (remaining.count() <= 0) {
      return std::nullopt;
    }
    pollfd input{STDIN_FILENO, POLLIN, 0};
    const int ready = poll(&input, 1, static_cast<int>(remaining.count()));
    if (ready < 0 && errno == EINTR) {
      continue;
    }
    if (ready <= 0) {
      return std::nullopt;
    }
    char character = '\0';
    const auto bytes = read(STDIN_FILENO, &character, 1);
    if (bytes < 0 && errno == EINTR) {
      continue;
    }
    if (bytes == 0 || character == '\n') {
      break;
    }
    if (bytes < 0 || token.size() >= 8192 || character < 0x21 ||
        character > 0x7e) {
      return std::nullopt;
    }
    token += character;
  }
  return token.empty() ? std::nullopt
                       : std::optional<std::string>{std::move(token)};
}

bool RunCommand(eng::SessionEngine& engine, app::SessionCommand command,
                const char* label) {
  const auto receipt = engine.Submit(std::move(command));
  if (receipt.wait_for(2s) != std::future_status::ready ||
      receipt.get().operation_id == 0) {
    return false;
  }
  const auto deadline = Clock::now() + 10s;
  while (Clock::now() < deadline) {
    for (const auto& result : engine.TakeResults()) {
      if (result.operation_id != receipt.get().operation_id ||
          result.error != app::ErrorCode::kNone) {
        std::cerr << "operation failed code=" << static_cast<int>(result.error)
                  << '\n';
        return false;
      }
      std::cout << label << '\n';
      return true;
    }
    std::this_thread::sleep_for(2ms);
  }
  return false;
}

int Run(int argc, char** argv) {
  if (argc < 3 || argc > 6) {
    return 2;
  }
  eng::SessionEngineOptions options;
  options.endpoint = argv[1];
  const std::string room = argv[2];
  rtc_client::media::ReceiverFactory factory;
  for (int index = 3; index < argc; ++index) {
    const std::string flag = argv[index];
    if (flag == "--development-allow-ws" && !options.development_allow_ws) {
      options.development_allow_ws = true;
    } else if (flag == "--audio-output" && !options.audio_receive &&
               index + 1 < argc) {
#if defined(RTC_WITH_AUDIO_RECEIVE)
      options.audio_receive =
          rtc_client::media::OutputProfile{argv[++index], 2, 0.25};
      factory = rtc_client::media::MakeWebRtcReceiver;
#else
      return 2;
#endif
    } else {
      return 2;
    }
  }
  options.control.action_timeout = options.audio_receive ? 8s : 3s;
  options.control.shutdown_timeout = options.audio_receive ? 10s : 5s;
  auto token = ReadToken();
  if (!token) {
    return 2;
  }
  auto engine = eng::SessionEngine::Create(
      options,
      std::make_shared<Credentials>(options.endpoint, std::move(*token)),
      std::move(factory));
  if (!engine ||
      !RunCommand(*engine, app::Connect{options.endpoint}, "connected")) {
    return 2;
  }
  for (int cycle = 0; cycle < 3; ++cycle) {
    if (!RunCommand(*engine, app::JoinRoom{room, "RK Engine check"},
                    "joined")) {
      return 2;
    }
    if (options.audio_receive) {
      const auto audio = engine->audio_status();
      if (!audio.enabled || audio.resources_closed || audio.backend.recording ||
          audio.backend.error != rtc_client::media::ReceiveError::kNone ||
          audio.generation != static_cast<std::uint64_t>(cycle + 1)) {
        return 2;
      }
    }
    if (!RunCommand(*engine, app::LeaveRoom{}, "left") ||
        !engine->audio_status().resources_closed) {
      return 2;
    }
  }
  if (!RunCommand(*engine, app::Shutdown{}, "shutdown") ||
      !engine->snapshot().transport_closed ||
      engine->snapshot().phase != app::SessionPhase::kStopped) {
    return 2;
  }
  std::cout << "PASS\n";
  return 0;
}
}  // namespace

int main(int argc, char** argv) {
  try {
    return Run(argc, argv);
  } catch (...) {
    std::cerr << "live session test failed (details redacted)\n";
    return 2;
  }
}
