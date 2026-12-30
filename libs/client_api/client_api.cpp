// Copyright (c) 2026 rtc-rk-win contributors.
/** @file client_api.cpp
 *  @brief Exception-contained, bounded C facade over the session Engine.
 */
#include "rtc_client/client_api.h"
#include <cmath>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <future>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

#include "rtc_client/application/members.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/application/token_cache.h"
#include "rtc_client/engine/session_engine.h"
#include "rtc_client/engine/settings.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/media/receiver.h"

namespace app = rtc_client::application;
namespace eng = rtc_client::engine;

struct rtc_client_v1 {
  struct Receipt {
    std::uint64_t id = 0;
    std::shared_future<app::Submission> future;
  };
  std::string endpoint;
  std::shared_ptr<app::TokenCache> credentials;
  std::unique_ptr<eng::SessionEngine> engine;
  std::mutex mutex;
  std::vector<Receipt> receipts;
  Receipt shutdown;
  std::uint64_t next_request = 1;
  std::vector<app::OperationCompleted> results;
  std::size_t next_result = 0;
};

namespace {
template <typename Function>
rtc_client_status Boundary(Function function) noexcept {
  try {
    return function();
  } catch (...) {
    // Allocation and dependency exceptions never cross a C boundary.
    return RTC_CLIENT_INTERNAL;
  }
}

template <typename Struct>
bool ValidStruct(const Struct* value) {
  return value && value->struct_size >= sizeof(Struct) &&
         value->abi_version == RTC_CLIENT_ABI_V1;
}

bool ValidText(rtc_client_text_v1 text, std::size_t maximum) {
  return text.size <= maximum && (text.size == 0 || text.data) &&
         (text.size == 0 || std::string_view(text.data, text.size).find('\0') ==
                                std::string_view::npos);
}

std::string CopyText(rtc_client_text_v1 text) {
  return text.size == 0 ? std::string{} : std::string(text.data, text.size);
}

std::uint32_t Error(app::ErrorCode error) {
  switch (error) {
    case app::ErrorCode::kNone:
      return RTC_CLIENT_ERROR_NONE;
    case app::ErrorCode::kInvalidArgument:
      return RTC_CLIENT_ERROR_INVALID_ARGUMENT;
    case app::ErrorCode::kInvalidState:
      return RTC_CLIENT_ERROR_INVALID_STATE;
    case app::ErrorCode::kBusy:
      return RTC_CLIENT_ERROR_BUSY;
    case app::ErrorCode::kCapacity:
      return RTC_CLIENT_ERROR_CAPACITY;
    case app::ErrorCode::kStopped:
      return RTC_CLIENT_ERROR_STOPPED;
    case app::ErrorCode::kPortRejected:
      return RTC_CLIENT_ERROR_PORT_REJECTED;
    case app::ErrorCode::kNetwork:
      return RTC_CLIENT_ERROR_NETWORK;
    case app::ErrorCode::kUnauthorized:
      return RTC_CLIENT_ERROR_UNAUTHORIZED;
    case app::ErrorCode::kTimeout:
      return RTC_CLIENT_ERROR_TIMEOUT;
    case app::ErrorCode::kCancelled:
      return RTC_CLIENT_ERROR_CANCELLED;
    case app::ErrorCode::kInternal:
      return RTC_CLIENT_ERROR_INTERNAL;
    case app::ErrorCode::kConfiguration:
      return RTC_CLIENT_ERROR_CONFIGURATION;
    case app::ErrorCode::kProtocol:
      return RTC_CLIENT_ERROR_PROTOCOL;
    case app::ErrorCode::kTls:
      return RTC_CLIENT_ERROR_TLS;
    case app::ErrorCode::kForbidden:
      return RTC_CLIENT_ERROR_FORBIDDEN;
    case app::ErrorCode::kMediaModeConflict:
      return RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT;
  }
  return RTC_CLIENT_ERROR_INTERNAL;
}

std::uint32_t Kind(app::CommandKind kind) {
  switch (kind) {
    case app::CommandKind::kConnect:
      return RTC_CLIENT_CONNECT;
    case app::CommandKind::kJoin:
      return RTC_CLIENT_JOIN;
    case app::CommandKind::kLeave:
      return RTC_CLIENT_LEAVE;
    case app::CommandKind::kDisconnect:
      return RTC_CLIENT_DISCONNECT;
    case app::CommandKind::kShutdown:
      return RTC_CLIENT_SHUTDOWN;
    case app::CommandKind::kSetOutputGain:
      return RTC_CLIENT_SET_OUTPUT_GAIN;
  }
  return std::numeric_limits<std::uint32_t>::max();
}

std::uint32_t Phase(app::SessionPhase phase) {
  switch (phase) {
    case app::SessionPhase::kIdle:
      return RTC_CLIENT_IDLE;
    case app::SessionPhase::kConnecting:
      return RTC_CLIENT_CONNECTING;
    case app::SessionPhase::kReady:
      return RTC_CLIENT_READY;
    case app::SessionPhase::kJoining:
      return RTC_CLIENT_JOINING;
    case app::SessionPhase::kJoined:
      return RTC_CLIENT_JOINED;
    case app::SessionPhase::kLeaving:
      return RTC_CLIENT_LEAVING;
    case app::SessionPhase::kClosing:
      return RTC_CLIENT_CLOSING;
    case app::SessionPhase::kStopped:
      return RTC_CLIENT_STOPPED;
    case app::SessionPhase::kFailed:
      return RTC_CLIENT_FAILED;
  }
  return RTC_CLIENT_FAILED;
}

std::optional<app::SessionCommand> Command(const rtc_client_command_v1& command,
                                           const std::string& endpoint) {
  switch (command.kind) {
    case RTC_CLIENT_CONNECT:
      return app::Connect{endpoint};
    case RTC_CLIENT_JOIN:
      return app::JoinRoom{CopyText(command.room_id),
                           CopyText(command.display)};
    case RTC_CLIENT_LEAVE:
      return app::LeaveRoom{};
    case RTC_CLIENT_DISCONNECT:
      return app::Disconnect{};
    case RTC_CLIENT_SHUTDOWN:
      return app::Shutdown{};
    default:
      return std::nullopt;
  }
}
}  // namespace

namespace {
rtc_client_status QueueCommand(rtc_client_v1* client,
                               app::SessionCommand command,
                               uint64_t* request_id) {
  std::lock_guard<std::mutex> lock(client->mutex);
  const bool shutdown = std::holds_alternative<app::Shutdown>(command);
  if (shutdown && client->shutdown.id != 0) {
    *request_id = client->shutdown.id;
    return RTC_CLIENT_OK;
  }
  auto* slot = &client->shutdown;
  if (!shutdown) {
    if (client->next_result < client->results.size()) {
      return RTC_CLIENT_CAPACITY;
    }
    const auto found =
        std::find_if(client->receipts.begin(), client->receipts.end(),
                     [](const auto& receipt) { return receipt.id == 0; });
    if (found == client->receipts.end()) {
      return RTC_CLIENT_CAPACITY;
    }
    slot = &*found;
  }
  if (!shutdown &&
      client->next_request == std::numeric_limits<std::uint64_t>::max()) {
    return RTC_CLIENT_CAPACITY;
  }
  slot->future = client->engine->Submit(std::move(command));
  slot->id = shutdown ? std::numeric_limits<std::uint64_t>::max()
                      : client->next_request++;
  *request_id = slot->id;
  return RTC_CLIENT_OK;
}

rtc_client_status Create(const rtc_client_options_v1* options,
                         rtc_client_v1** output, eng::SettingsPolicy policy,
                         bool resume = false) {
  return Boundary([&]() -> rtc_client_status {
    if (!options || !output || *output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(options)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    if (!ValidText(options->settings_json, 16384) ||
        options->settings_json.size == 0) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    auto settings =
        eng::DecodeSettings(std::string_view(options->settings_json.data,
                                             options->settings_json.size),
                            policy);
    if (!settings.options) {
      return RTC_CLIENT_CONFIGURATION;
    }
    if (!app::SupportedMediaPreference(settings.options->media_preference)) {
      return RTC_CLIENT_UNSUPPORTED;
    }
    auto client = std::make_unique<rtc_client_v1>();
    client->endpoint = settings.options->endpoint;
    client->receipts.resize(settings.options->command_capacity);
    client->credentials = std::make_shared<app::TokenCache>(client->endpoint);
    rtc_client::media::ReceiverFactory receiver_factory;
#if defined(RTC_WITH_AUDIO_RECEIVE)
    receiver_factory = rtc_client::media::MakeWebRtcReceiver;
#else
    if (settings.options->audio_receive) {
      return RTC_CLIENT_CONFIGURATION;
    }
#endif
    settings.options->resume_session = resume;
    client->engine = eng::SessionEngine::Create(
        *settings.options, client->credentials, std::move(receiver_factory));
    if (!client->engine) {
      return RTC_CLIENT_INTERNAL;
    }
    *output = client.release();
    return RTC_CLIENT_OK;
  });
}
}  // namespace

extern "C" {
uint32_t rtc_client_v1_abi_version(void) {
  return RTC_CLIENT_ABI_V1;
}

rtc_client_status rtc_client_v1_create(const rtc_client_options_v1* options,
                                       rtc_client_v1** output) {
  return Create(options, output, eng::SettingsPolicy::kProduction);
}

rtc_client_status rtc_client_v1_create_development(
    const rtc_client_options_v1* options, uint32_t allow_plaintext,
    rtc_client_v1** output) {
  if (allow_plaintext > 1) {
    return RTC_CLIENT_INVALID_ARGUMENT;
  }
  return Create(options, output,
                allow_plaintext == 1
                    ? eng::SettingsPolicy::kDevelopmentPlaintext
                    : eng::SettingsPolicy::kProduction);
}

rtc_client_status rtc_client_v1_create_recoverable(
    const rtc_client_options_v1* options, uint32_t allow_plaintext,
    rtc_client_v1** output) {
  if (allow_plaintext > 1)
    return RTC_CLIENT_INVALID_ARGUMENT;
  return Create(options, output,
                allow_plaintext ? eng::SettingsPolicy::kDevelopmentPlaintext
                                : eng::SettingsPolicy::kProduction,
                true);
}

rtc_client_status rtc_client_v1_replace_token(rtc_client_v1* client,
                                              rtc_client_text_v1 token,
                                              uint32_t ttl_ms) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !ValidText(token, 8192) || ttl_ms == 0 ||
        ttl_ms > 86400000) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    return client->credentials->Replace(CopyText(token),
                                        std::chrono::steady_clock::now() +
                                            std::chrono::milliseconds(ttl_ms))
               ? RTC_CLIENT_OK
               : RTC_CLIENT_INVALID_ARGUMENT;
  });
}

rtc_client_status rtc_client_v1_clear_token(rtc_client_v1* client) {
  return Boundary([&]() -> rtc_client_status {
    if (!client) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    client->credentials->Clear();
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_submit(rtc_client_v1* client,
                                       const rtc_client_command_v1* command,
                                       uint64_t* request_id) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !command || !request_id) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    *request_id = 0;
    if (!ValidStruct(command)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    if (command->reserved != 0 || !ValidText(command->room_id, 64) ||
        !ValidText(command->display, 64) ||
        (command->kind != RTC_CLIENT_JOIN &&
         (command->room_id.size != 0 || command->display.size != 0))) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    auto typed = Command(*command, client->endpoint);
    if (!typed) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    return QueueCommand(client, std::move(*typed), request_id);
  });
}

rtc_client_status rtc_client_v1_set_output_gain(rtc_client_v1* client,
                                                double gain,
                                                uint64_t* request_id) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !request_id) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    *request_id = 0;
    if (!std::isfinite(gain) || gain < 0 || gain > 1) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    return QueueCommand(client, app::SetOutputGain{gain}, request_id);
  });
}

rtc_client_status rtc_client_v1_poll_submission(
    rtc_client_v1* client, uint64_t request_id,
    rtc_client_submission_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output || request_id == 0) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    std::lock_guard<std::mutex> lock(client->mutex);
    auto* slot = &client->shutdown;
    if (slot->id != request_id) {
      const auto found =
          std::find_if(client->receipts.begin(), client->receipts.end(),
                       [request_id](const auto& receipt) {
                         return receipt.id == request_id;
                       });
      if (found == client->receipts.end()) {
        return RTC_CLIENT_NOT_FOUND;
      }
      slot = &*found;
    }
    if (slot->future.wait_for(std::chrono::milliseconds(0)) !=
        std::future_status::ready) {
      return RTC_CLIENT_PENDING;
    }
    const auto result = slot->future.get();
    *output = {sizeof(*output), RTC_CLIENT_ABI_V1, result.operation_id,
               Error(result.error), result.reused ? 1u : 0u};
    if (slot != &client->shutdown) {
      *slot = {};
    }
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_poll_result(rtc_client_v1* client,
                                            rtc_client_result_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    std::lock_guard<std::mutex> lock(client->mutex);
    if (client->next_result == client->results.size()) {
      client->results = client->engine->TakeResults();
      client->next_result = 0;
    }
    if (client->results.empty()) {
      return RTC_CLIENT_EMPTY;
    }
    const auto& result = client->results[client->next_result++];
    *output = {sizeof(*output),
               RTC_CLIENT_ABI_V1,
               result.operation_id,
               result.generation,
               Kind(result.command),
               Error(result.error),
               Error(result.cleanup_error),
               result.transport_closed ? 1u : 0u};
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_snapshot(rtc_client_v1* client,
                                         rtc_client_snapshot_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    const auto snapshot = client->engine->snapshot();
    if (snapshot.room_id.size() > 64) {
      return RTC_CLIENT_INTERNAL;
    }
    rtc_client_snapshot_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.revision = snapshot.revision;
    value.generation = snapshot.generation;
    value.active_operation = snapshot.active_operation;
    value.phase = Phase(snapshot.phase);
    value.last_error = Error(snapshot.last_error);
    value.cleanup_error = Error(snapshot.cleanup_error);
    value.transport_closed = snapshot.transport_closed ? 1u : 0u;
    value.shutdown_requested = snapshot.shutdown_requested ? 1u : 0u;
    value.room_size = static_cast<uint32_t>(snapshot.room_id.size());
    std::copy(snapshot.room_id.begin(), snapshot.room_id.end(), value.room_id);
    *output = value;
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_media_transition(
    rtc_client_v1* client, rtc_client_media_transition_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    const auto state = client->engine->media_mode();
    rtc_client_media_transition_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.revision = state.transition_revision;
    value.generation = state.generation;
    value.target = state.target == app::MediaMode::kSfu
                       ? RTC_CLIENT_MODE_SFU
                       : state.target == app::MediaMode::kP2p
                             ? RTC_CLIENT_MODE_P2P
                             : RTC_CLIENT_MODE_UNKNOWN;
    value.phase = state.phase;
    value.error = Error(static_cast<app::ErrorCode>(state.switch_error));
    value.automatic_supported = state.automatic_supported ? 1u : 0u;
    *output = value;
    return RTC_CLIENT_OK;
  });
}
rtc_client_status rtc_client_v1_media_mode(rtc_client_v1* client,
                                           rtc_client_media_mode_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    const auto state = client->engine->media_mode();
    rtc_client_media_mode_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.revision = state.revision;
    value.generation = state.generation;
    switch (state.preference) {
      case app::MediaPreference::kAuto:
      case app::MediaPreference::kP2p:  // Reserved legacy preference.
        value.preference = RTC_CLIENT_PREFERENCE_AUTO;
        break;
      case app::MediaPreference::kSfu:
        value.preference = RTC_CLIENT_PREFERENCE_SFU;
        break;
    }
    switch (state.actual) {
      case app::MediaMode::kUnknown:
        value.actual = RTC_CLIENT_MODE_UNKNOWN;
        break;
      case app::MediaMode::kSfu:
        value.actual = RTC_CLIENT_MODE_SFU;
        break;
      case app::MediaMode::kP2p:
        value.actual = RTC_CLIENT_MODE_P2P;
        break;
    }
    value.sfu_supported = state.sfu_supported ? 1u : 0u;
    value.p2p_supported = state.p2p_supported ? 1u : 0u;
    *output = value;
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_safety_mute(rtc_client_v1* client) {
  return Boundary([&]() -> rtc_client_status {
    if (!client) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    client->engine->SafetyMute();
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_recovery_remaining_ms(rtc_client_v1* client,
                                                      int64_t* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output)
      return RTC_CLIENT_INVALID_ARGUMENT;
    const auto deadline = client->engine->recovery_deadline();
    *output =
        deadline ? std::max<std::int64_t>(
                       0, std::chrono::duration_cast<std::chrono::milliseconds>(
                              *deadline - std::chrono::steady_clock::now())
                              .count())
                 : -1;
    return RTC_CLIENT_OK;
  });
}
rtc_client_status rtc_client_v1_capture_snapshot(
    rtc_client_v1* client, rtc_client_capture_snapshot_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output)
      return RTC_CLIENT_INVALID_ARGUMENT;
    if (!ValidStruct(output))
      return RTC_CLIENT_ABI_MISMATCH;
    const auto status = client->engine->audio_status();
    const auto& capture = status.backend.capture;
    rtc_client_capture_snapshot_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.generation = status.generation;
    value.configured = !status.resources_closed && capture.configured;
    value.recording = !status.resources_closed && capture.running;
    value.resources_closed = status.resources_closed;
    value.error = static_cast<std::uint32_t>(capture.error);
    value.counters_available =
        !status.resources_closed && capture.counters_available;
    value.blocks = capture.blocks;
    value.samples = capture.samples;
    value.nonzero_samples = capture.nonzero_samples;
    value.peak = capture.peak;
    if (value.configured) {
      value.hardware_rate = 48000;
      value.hardware_channels = 2;
      value.hardware_bits = 32;
      value.normalized_rate = 48000;
      value.normalized_channels = 1;
      value.normalized_bits = 16;
    }
    *output = value;
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_audio_snapshot(
    rtc_client_v1* client, rtc_client_audio_snapshot_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    const auto status = client->engine->audio_status();
    rtc_client_audio_snapshot_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.generation = status.generation;
    value.answers = status.answers;
    value.enabled = status.enabled ? 1u : 0u;
    value.resources_closed = status.resources_closed ? 1u : 0u;
    using rtc_client::media::ReceiveError;
    switch (status.backend.error) {
      case ReceiveError::kNone:
        value.error = 0;
        break;
      case ReceiveError::kInvalidArgument:
        value.error = 1;
        break;
      case ReceiveError::kDevice:
        value.error = 2;
        break;
      case ReceiveError::kSdp:
        value.error = 3;
        break;
      case ReceiveError::kTimeout:
        value.error = 4;
        break;
      case ReceiveError::kNetwork:
        value.error = 5;
        break;
      case ReceiveError::kInternal:
        value.error = 6;
        break;
    }
    value.audio_tracks = status.backend.audio_tracks;
    value.configured_channels = status.backend.configured_channels;
    value.connected = status.backend.connected ? 1u : 0u;
    value.playing = status.backend.playing ? 1u : 0u;
    value.recording = status.backend.recording ? 1u : 0u;
    *output = value;
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_destroy(rtc_client_v1** client) {
  return Boundary([&]() -> rtc_client_status {
    if (!client) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    delete *client;
    *client = nullptr;
    return RTC_CLIENT_OK;
  });
}
rtc_client_status rtc_client_v1_members(rtc_client_v1* client,
                                        rtc_client_members_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    const auto snapshot = client->engine->members();
    if (snapshot.members.size() > RTC_CLIENT_MAX_ROOM_MEMBERS) {
      return RTC_CLIENT_INTERNAL;
    }
    rtc_client_members_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.revision = snapshot.revision;
    value.generation = snapshot.generation;
    value.ready = snapshot.ready ? 1u : 0u;
    value.count = static_cast<std::uint32_t>(snapshot.members.size());
    for (std::size_t index = 0; index < snapshot.members.size(); ++index) {
      const auto& member = snapshot.members[index];
      if (member.uid.size() > 256 || member.display.size() > 256) {
        return RTC_CLIENT_INTERNAL;
      }
      std::copy(member.uid.begin(), member.uid.end(), value.members[index].uid);
      std::copy(member.display.begin(), member.display.end(),
                value.members[index].display);
    }
    *output = value;
    return RTC_CLIENT_OK;
  });
}

rtc_client_status rtc_client_v1_audio_statistics(
    rtc_client_v1* client, rtc_client_audio_statistics_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
    const auto status = client->engine->audio_status();
    const auto& statistics = status.backend.statistics;
    rtc_client_audio_statistics_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.generation = status.generation;
    value.sample_id = statistics.sample_id;
    value.packets = statistics.packets;
    value.bytes = statistics.bytes;
    value.lost = statistics.lost;
    value.max_jitter_seconds = statistics.max_jitter_seconds;
    value.streams = statistics.streams;
    value.available = statistics.available;
    *output = value;
    return RTC_CLIENT_OK;
  });
}
rtc_client_status rtc_client_v1_list_output_devices(
    rtc_client_output_devices_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!output) {
      return RTC_CLIENT_INVALID_ARGUMENT;
    }
    if (!ValidStruct(output)) {
      return RTC_CLIENT_ABI_MISMATCH;
    }
#if defined(RTC_WITH_AUDIO_RECEIVE)
    const auto inventory = rtc_client::media::ListWebRtcOutputDevices();
    if (inventory.error != rtc_client::media::ReceiveError::kNone) {
      return RTC_CLIENT_INTERNAL;
    }
    if (inventory.devices.size() > RTC_CLIENT_OUTPUT_DEVICE_CAPACITY) {
      return RTC_CLIENT_CAPACITY;
    }
    auto value = std::make_unique<rtc_client_output_devices_v1>();
    value->struct_size = sizeof(*value);
    value->abi_version = RTC_CLIENT_ABI_V1;
    value->count = static_cast<std::uint32_t>(inventory.devices.size());
    value->unavailable_entries = inventory.unavailable_entries;
    for (std::size_t index = 0; index < inventory.devices.size(); ++index) {
      const auto& device = inventory.devices[index];
      if (device.identity.size() >= RTC_CLIENT_OUTPUT_DEVICE_TEXT_CAPACITY ||
          device.name.size() >= RTC_CLIENT_OUTPUT_DEVICE_TEXT_CAPACITY ||
          device.identity.find('\0') != std::string::npos ||
          device.name.find('\0') != std::string::npos) {
        return RTC_CLIENT_CAPACITY;
      }
      std::copy(device.identity.begin(), device.identity.end(),
                value->devices[index].identity);
      std::copy(device.name.begin(), device.name.end(),
                value->devices[index].name);
    }
    *output = *value;
    return RTC_CLIENT_OK;
#else
    return RTC_CLIENT_UNSUPPORTED;
#endif
  });
}
rtc_client_status rtc_client_v1_set_video_scene(
    rtc_client_v1* client, const rtc_client_video_scene_v1* input) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !input)
      return RTC_CLIENT_INVALID_ARGUMENT;
    if (!ValidStruct(input))
      return RTC_CLIENT_ABI_MISMATCH;
    if (input->count > RTC_CLIENT_VIDEO_VIEW_CAPACITY)
      return RTC_CLIENT_CAPACITY;
    rtc_client::RenderScene scene;
    scene.generation = input->generation;
    scene.revision = input->revision;
    for (std::size_t i = 0; i < input->count; ++i) {
      const auto& view = input->views[i];
      if (!ValidText(view.mid, 256) || !ValidText(view.producer_id, 256) ||
          !ValidText(view.uid, 256))
        return RTC_CLIENT_INVALID_ARGUMENT;
      scene.views.push_back({view.id,
                             CopyText(view.mid),
                             CopyText(view.producer_id),
                             CopyText(view.uid),
                             {view.x, view.y, view.width, view.height}});
    }
    if (!rtc_client::media::ValidVideoScene(scene))
      return RTC_CLIENT_INVALID_ARGUMENT;
    if (!client->engine->audio_status().backend.video.enabled)
      return RTC_CLIENT_UNSUPPORTED;
    return client->engine->SetVideoScene(std::move(scene)) ? RTC_CLIENT_OK
                                                           : RTC_CLIENT_PENDING;
  });
}
rtc_client_status rtc_client_v1_video_snapshot(
    rtc_client_v1* client, rtc_client_video_snapshot_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output)
      return RTC_CLIENT_INVALID_ARGUMENT;
    if (!ValidStruct(output))
      return RTC_CLIENT_ABI_MISMATCH;
    const auto status = client->engine->audio_status();
    const auto& video = status.backend.video;
    rtc_client_video_snapshot_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.generation = status.generation;
    value.scene_revision = video.scene_revision;
    value.requested_revision = video.requested_revision;
    value.completed_revision = video.completed_revision;
    if (video.tracks.size() > RTC_CLIENT_VIDEO_ROUTE_CAPACITY)
      return RTC_CLIENT_CAPACITY;
    value.route_count = static_cast<std::uint32_t>(video.tracks.size());
    for (std::size_t i = 0; i < video.tracks.size(); ++i) {
      const auto& track = video.tracks[i];
      if (track.mid.size() > 256 || track.producer_id.size() > 256 ||
          track.uid.size() > 256)
        return RTC_CLIENT_CAPACITY;
      std::copy(track.mid.begin(), track.mid.end(), value.routes[i].mid);
      std::copy(track.producer_id.begin(), track.producer_id.end(),
                value.routes[i].producer_id);
      std::copy(track.uid.begin(), track.uid.end(), value.routes[i].uid);
      value.routes[i].width = video.route_widths[i];
      value.routes[i].height = video.route_heights[i];
      value.routes[i].source =
          track.source == rtc_client::media::RemoteSource::kScreen ? 2 : 1;
    }
    value.decoder_created = video.decoder_created;
    value.all_packets = video.all_packets;
    value.all_bytes = video.all_bytes;
    value.received_frames = video.received_frames;
    value.pli_requests = video.pli_requests;
    value.inbound_streams = video.inbound_streams;
    value.inbound_available = video.inbound_available;
    value.report_received = video.report_received;
    value.sink_bound = video.sink_bound;
    value.decoder_configured = video.decoder_configured;
    value.decoder_inputs = video.decoder_inputs;
    value.decoder_outputs = video.decoder_outputs;
    value.decoder_faults = video.decoder_faults;
    value.decoder_code = video.decoder_code;
    value.decoder_native_code = video.decoder_native_code;
    value.accepted_frames = video.accepted_frames;
    value.rejected_frames = video.rejected_frames;
    value.unsupported_frames = video.unsupported_frames;
    value.packets = video.packets;
    value.bytes = video.bytes;
    value.decoded_frames = video.decoded_frames;
    value.width = video.width;
    value.height = video.height;
    value.statistics_available = video.statistics_available;
    value.submitted_frames = video.renderer.presenter.submitted;
    value.released_frames = video.renderer.presenter.released;
    value.enabled = video.enabled;
    value.closed = status.resources_closed || video.renderer.closed;
    value.scene_error = video.scene_error;
    value.presenter_status =
        static_cast<std::uint32_t>(video.renderer.presenter.status);
    if (video.selected) {
      const auto& track = *video.selected;
      if (track.mid.size() > 256 || track.producer_id.size() > 256 ||
          track.uid.size() > 256)
        return RTC_CLIENT_CAPACITY;
      value.selected = 1;
      value.source =
          track.source == rtc_client::media::RemoteSource::kScreen ? 2 : 1;
      std::copy(track.mid.begin(), track.mid.end(), value.mid);
      std::copy(track.producer_id.begin(), track.producer_id.end(),
                value.producer_id);
      std::copy(track.uid.begin(), track.uid.end(), value.uid);
    }
    for (std::size_t i = 0; i < video.renderer.views.size(); ++i)
      value.views[i] = {video.renderer.views[i].id,
                        video.renderer.views[i].committed};
    *output = value;
    return RTC_CLIENT_OK;
  });
}
rtc_client_status rtc_client_v1_member_details(
    rtc_client_v1* client, rtc_client_member_details_v1* output) {
  return Boundary([&]() -> rtc_client_status {
    if (!client || !output)
      return RTC_CLIENT_INVALID_ARGUMENT;
    if (!ValidStruct(output))
      return RTC_CLIENT_ABI_MISMATCH;
    const auto state = client->engine->members();
    if (state.members.size() > RTC_CLIENT_MAX_ROOM_MEMBERS)
      return RTC_CLIENT_CAPACITY;
    rtc_client_member_details_v1 value{};
    value.struct_size = sizeof(value);
    value.abi_version = RTC_CLIENT_ABI_V1;
    value.generation = state.generation;
    value.revision = state.revision;
    value.ready = state.ready;
    value.talk_mode = state.talk_mode == "free"
                          ? 1
                          : state.talk_mode == "ptt"
                                ? 2
                                : state.talk_mode == "moderated" ? 3 : 0;
    value.floor_known = state.has_floor.has_value();
    value.has_floor = state.has_floor.value_or(false);
    value.count = static_cast<std::uint32_t>(state.members.size());
    for (std::size_t i = 0; i < state.members.size(); ++i) {
      const auto& member = state.members[i];
      auto& target = value.members[i];
      if (member.uid.size() > 256 || member.display.size() > 256)
        return RTC_CLIENT_CAPACITY;
      std::copy(member.uid.begin(), member.uid.end(), target.identity.uid);
      std::copy(member.display.begin(), member.display.end(),
                target.identity.display);
      auto boolean = [&](const std::optional<bool>& flag, std::uint32_t bit) {
        if (flag) {
          target.known |= bit;
          if (*flag)
            target.flags |= bit;
        }
      };
      boolean(member.muted, RTC_CLIENT_MEMBER_MUTED);
      boolean(member.speaking, RTC_CLIENT_MEMBER_SPEAKING);
      boolean(member.camera, RTC_CLIENT_MEMBER_CAMERA);
      boolean(member.screen, RTC_CLIENT_MEMBER_SCREEN);
      if (!member.role.empty()) {
        target.known |= RTC_CLIENT_MEMBER_HOST;
        if (member.role == "host")
          target.flags |= RTC_CLIENT_MEMBER_HOST;
      }
      if (member.audio_level) {
        target.known |= RTC_CLIENT_MEMBER_LEVEL;
        target.level = *member.audio_level;
      }
    }
    *output = value;
    return RTC_CLIENT_OK;
  });
}
}  // extern "C"
