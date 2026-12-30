// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_runtime.cpp
 *  @brief Connect/join and safe termination behind the stable application API.
 */
#include "rtc_client/client_gateway/session_runtime.h"

#include <chrono>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>

#include "rtc_client/client_api.h"
#include "rtc_client/client_gateway/release_guard.h"
#include "rtc_client/identity/credential.h"

namespace rtc_client::client_gateway {
application::MembersSnapshot SessionRuntime::members() const {
  rtc_client_member_details_v1 output{};
  output.struct_size = sizeof(output);
  output.abi_version = RTC_CLIENT_ABI_V1;
  application::MembersSnapshot result;
  if (rtc_client_v1_member_details(client_, &output) != RTC_CLIENT_OK ||
      output.count > RTC_CLIENT_MAX_ROOM_MEMBERS) {
    return result;
  }
  result.revision = output.revision;
  result.generation = output.generation;
  result.ready = output.ready != 0;
  result.talk_mode = output.talk_mode == 1
                         ? "free"
                         : output.talk_mode == 2
                               ? "ptt"
                               : output.talk_mode == 3 ? "moderated" : "";
  if (output.floor_known)
    result.has_floor = output.has_floor != 0;
  for (std::uint32_t index = 0; index < output.count; ++index) {
    const auto& source = output.members[index];
    application::RoomMember member{source.identity.uid,
                                   source.identity.display};
    auto boolean = [&](std::uint32_t bit) -> std::optional<bool> {
      return source.known & bit ? std::optional<bool>((source.flags & bit) != 0)
                                : std::nullopt;
    };
    member.muted = boolean(RTC_CLIENT_MEMBER_MUTED);
    member.speaking = boolean(RTC_CLIENT_MEMBER_SPEAKING);
    member.camera = boolean(RTC_CLIENT_MEMBER_CAMERA);
    member.screen = boolean(RTC_CLIENT_MEMBER_SCREEN);
    if (source.known & RTC_CLIENT_MEMBER_HOST)
      member.role = source.flags & RTC_CLIENT_MEMBER_HOST ? "host" : "member";
    if (source.known & RTC_CLIENT_MEMBER_LEVEL)
      member.audio_level = source.level;
    result.members.push_back(std::move(member));
  }
  return result;
}
rtc_client_media_transition_v1 SessionRuntime::media_transition() const {
  rtc_client_media_transition_v1 result{};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  if (rtc_client_v1_media_transition(client_, &result) != RTC_CLIENT_OK) {
    result = {};
  }
  return result;
}
rtc_client_media_mode_v1 SessionRuntime::media_mode() const {
  rtc_client_media_mode_v1 value{};
  value.struct_size = sizeof(value);
  value.abi_version = RTC_CLIENT_ABI_V1;
  if (rtc_client_v1_media_mode(client_, &value) != RTC_CLIENT_OK) {
    value = {};
  }
  return value;
}
rtc_client_audio_statistics_v1 SessionRuntime::audio_statistics() const {
  rtc_client_audio_statistics_v1 result{};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  if (rtc_client_v1_audio_statistics(client_, &result) != RTC_CLIENT_OK) {
    result.sample_id = 0;
    result.available = 0;
  }
  return result;
}
rtc_client_capture_snapshot_v1 SessionRuntime::capture_status() const {
  rtc_client_capture_snapshot_v1 value{};
  value.struct_size = sizeof(value);
  value.abi_version = RTC_CLIENT_ABI_V1;
  if (rtc_client_v1_capture_snapshot(client_, &value) != RTC_CLIENT_OK)
    value.error = 2;
  return value;
}
rtc_client_audio_snapshot_v1 SessionRuntime::audio_status() const {
  rtc_client_audio_snapshot_v1 result{};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  if (rtc_client_v1_audio_snapshot(client_, &result) != RTC_CLIENT_OK) {
    result.error = 6;
    result.resources_closed = 0;
  }
  return result;
}

std::unique_ptr<SessionRuntime> SessionRuntime::Create(
    const std::string& settings_json, std::string room, std::string display,
    bool allow_plaintext, bool recoverable) {
  if (settings_json.empty() || settings_json.size() > 16384 || room.empty() ||
      room.size() > 64 || display.size() > 64) {
    return nullptr;
  }
  rtc_client_options_v1 options{};
  options.struct_size = sizeof(options);
  options.abi_version = RTC_CLIENT_ABI_V1;
  options.settings_json = {settings_json.data(),
                           static_cast<std::uint32_t>(settings_json.size())};
  rtc_client_v1* client = nullptr;
  const auto created =
      recoverable
          ? rtc_client_v1_create_recoverable(&options, allow_plaintext, &client)
          : allow_plaintext
                ? rtc_client_v1_create_development(&options, 1, &client)
                : rtc_client_v1_create(&options, &client);
  if (created != RTC_CLIENT_OK) {
    return nullptr;
  }
  try {
    auto runtime = std::unique_ptr<SessionRuntime>(
        new SessionRuntime(client, std::move(room), std::move(display)));
    runtime->recoverable_ = recoverable;
    return runtime;
  } catch (...) {
    rtc_client_v1_destroy(&client);
    return nullptr;
  }
}

SessionRuntime::SessionRuntime(rtc_client_v1* client, std::string room,
                               std::string display)
    : client_(client), room_(std::move(room)), display_(std::move(display)) {}

SessionRuntime::~SessionRuntime() {
  std::optional<ReleaseGuard> guard;
  if (release_budget_.count() > 0) {
    try {
      guard.emplace(release_budget_);
    } catch (...) {
      // Still join synchronously if the OS cannot start a watchdog thread.
      std::fputs("rtc.release.watchdog_unavailable\n", stderr);
    }
  }
  rtc_client_v1_destroy(&client_);
}

bool SessionRuntime::Start(const identity::Credential& credential) {
  if (recoverable_ && !stopping_ && status_.phase == RuntimePhase::kFailed &&
      status_.transport_closed &&
      status_.cleanup_error == RTC_CLIENT_ERROR_NONE)
    status_ = {};
  const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
      credential.expires_at - std::chrono::steady_clock::now());
  if (status_.phase != RuntimePhase::kIdle || remaining.count() <= 0 ||
      remaining.count() > 86400000 || credential.token.size() > 8192) {
    return false;
  }
  const rtc_client_text_v1 token{
      credential.token.data(),
      static_cast<std::uint32_t>(credential.token.size())};
  if (rtc_client_v1_replace_token(
          client_, token, static_cast<std::uint32_t>(remaining.count())) !=
      RTC_CLIENT_OK) {
    return false;
  }
  if (!Submit(RTC_CLIENT_CONNECT, normal_)) {
    return false;
  }
  status_.phase = RuntimePhase::kConnecting;
  status_.transport_closed = false;  // No quiescence claim while connecting.
  return true;
}

bool SessionRuntime::Submit(std::uint32_t kind, Pending& pending) {
  rtc_client_command_v1 command{};
  command.struct_size = sizeof(command);
  command.abi_version = RTC_CLIENT_ABI_V1;
  command.kind = kind;
  if (kind == RTC_CLIENT_JOIN) {
    command.room_id = {room_.data(), static_cast<std::uint32_t>(room_.size())};
    command.display = {display_.data(),
                       static_cast<std::uint32_t>(display_.size())};
  }
  std::uint64_t request = 0;
  if (rtc_client_v1_submit(client_, &command, &request) != RTC_CLIENT_OK) {
    RecordError(RTC_CLIENT_ERROR_INTERNAL);
    return false;
  }
  pending = {request, 0, kind};
  return true;
}

void SessionRuntime::RecordError(std::uint32_t error) {
  if (status_.error == RTC_CLIENT_ERROR_NONE) {
    if (error == RTC_CLIENT_ERROR_NONE) {
      error = RTC_CLIENT_ERROR_INTERNAL;
    }
    status_.error = error;
  }
}

bool SessionRuntime::PauseForRetry(bool closed) {
  if (!recoverable_ || stopping_ || !closed || normal_.operation ||
      normal_.request || status_.cleanup_error != RTC_CLIENT_ERROR_NONE ||
      (status_.error != RTC_CLIENT_ERROR_NETWORK &&
       status_.error != RTC_CLIENT_ERROR_TIMEOUT))
    return false;
  rtc_client_v1_safety_mute(client_);
  rtc_client_v1_clear_token(client_);
  status_.transport_closed = true;
  status_.phase = RuntimePhase::kFailed;
  return true;
}

void SessionRuntime::RequestStop() {
  if (stopping_ || finished()) {
    return;
  }
  stopping_ = true;
  rtc_client_v1_safety_mute(client_);
  status_.phase = RuntimePhase::kStopping;
  if (!Submit(RTC_CLIENT_SHUTDOWN, shutdown_)) {
    status_.phase = RuntimePhase::kFailed;
  }
}

bool SessionRuntime::SetOutputGain(double gain) {
  status_.gain_error = RTC_CLIENT_ERROR_NONE;
  if (!std::isfinite(gain) || gain < 0 || gain > 1) {
    status_.gain_error = RTC_CLIENT_ERROR_INVALID_ARGUMENT;
    return false;
  }
  if (stopping_) {
    status_.gain_error = RTC_CLIENT_ERROR_CANCELLED;
    return false;
  }
  if (status_.phase != RuntimePhase::kRunning || normal_.request ||
      normal_.operation) {
    status_.gain_error = RTC_CLIENT_ERROR_INVALID_STATE;
    return false;
  }
  std::uint64_t request = 0;
  const auto result = rtc_client_v1_set_output_gain(client_, gain, &request);
  if (result != RTC_CLIENT_OK) {
    status_.gain_error = result == RTC_CLIENT_CAPACITY
                             ? RTC_CLIENT_ERROR_CAPACITY
                             : RTC_CLIENT_ERROR_INTERNAL;
    return false;
  }
  pending_gain_ = gain;
  normal_ = {request, 0, RTC_CLIENT_SET_OUTPUT_GAIN};
  status_.gain_pending = true;
  return true;
}

bool SessionRuntime::PollReceipt(Pending& pending) {
  if (pending.request == 0) {
    return true;
  }
  rtc_client_submission_v1 receipt{};
  receipt.struct_size = sizeof(receipt);
  receipt.abi_version = RTC_CLIENT_ABI_V1;
  const auto polled =
      rtc_client_v1_poll_submission(client_, pending.request, &receipt);
  if (polled == RTC_CLIENT_PENDING) {
    return false;
  }
  pending.request = 0;
  if (polled != RTC_CLIENT_OK || receipt.operation_id == 0) {
    if (pending.kind == RTC_CLIENT_SET_OUTPUT_GAIN) {
      status_.gain_pending = false;
      status_.gain_error =
          polled == RTC_CLIENT_OK
              ? receipt.error
              : static_cast<std::uint32_t>(RTC_CLIENT_ERROR_INTERNAL);
    }
    if (!(stopping_ && pending.kind != RTC_CLIENT_SHUTDOWN &&
          polled == RTC_CLIENT_OK &&
          receipt.error == RTC_CLIENT_ERROR_STOPPED)) {
      RecordError(polled == RTC_CLIENT_OK
                      ? receipt.error
                      : static_cast<std::uint32_t>(RTC_CLIENT_ERROR_INTERNAL));
    }
    if (pending.kind == RTC_CLIENT_SHUTDOWN) {
      status_.phase = RuntimePhase::kFailed;
    } else {
      RequestStop();
    }
    return true;
  }
  pending.operation = receipt.operation_id;
  return true;
}

void SessionRuntime::Complete(const rtc_client_result_v1& result) {
  if (result.operation_id == shutdown_.operation) {
    shutdown_.operation = 0;
    status_.transport_closed = result.transport_closed != 0;
    if (result.cleanup_error != RTC_CLIENT_ERROR_NONE) {
      status_.cleanup_error = result.cleanup_error;
    }
    if (result.error != RTC_CLIENT_ERROR_NONE) {
      RecordError(result.error);
    }
    if (!status_.transport_closed ||
        result.cleanup_error != RTC_CLIENT_ERROR_NONE) {
      RecordError(result.cleanup_error);
    }
    rtc_client_v1_clear_token(client_);
    status_.phase = status_.error == RTC_CLIENT_ERROR_NONE
                        ? RuntimePhase::kStopped
                        : RuntimePhase::kFailed;
    return;
  }
  if (result.operation_id != normal_.operation) {
    RecordError(RTC_CLIENT_ERROR_INTERNAL);
    RequestStop();
    return;
  }
  normal_.operation = 0;
  if (normal_.kind == RTC_CLIENT_SET_OUTPUT_GAIN) {
    status_.gain_pending = false;
    status_.gain_error = result.error;
    if (result.error == RTC_CLIENT_ERROR_NONE) {
      status_.applied_gain = pending_gain_;
    }
    if (result.error == RTC_CLIENT_ERROR_NONE ||
        result.error == RTC_CLIENT_ERROR_INVALID_ARGUMENT ||
        result.error == RTC_CLIENT_ERROR_INVALID_STATE ||
        result.error == RTC_CLIENT_ERROR_CONFIGURATION ||
        result.error == RTC_CLIENT_ERROR_CAPACITY ||
        result.error == RTC_CLIENT_ERROR_BUSY) {
      return;
    }
  }
  if (result.error != RTC_CLIENT_ERROR_NONE) {
    if (!(stopping_ && result.error == RTC_CLIENT_ERROR_CANCELLED)) {
      RecordError(result.error);
    }
    if (result.cleanup_error != RTC_CLIENT_ERROR_NONE) {
      status_.cleanup_error = result.cleanup_error;
    }
    if (!PauseForRetry(result.transport_closed != 0))
      RequestStop();
  } else if (!stopping_) {
    if (normal_.kind == RTC_CLIENT_CONNECT) {
      if (Submit(RTC_CLIENT_JOIN, normal_)) {
        status_.phase = RuntimePhase::kJoining;
      } else {
        RequestStop();
      }
    } else {
      status_.phase = RuntimePhase::kRunning;
    }
  }
}

void SessionRuntime::Tick() {
  if (finished() || status_.phase == RuntimePhase::kIdle) {
    return;
  }
  // The credential authenticates a new transport. Its cache expiry does not
  // revoke the server-authenticated live connection or impose a call duration.
  // A terminal may race its receipt publication: don't consume terminals until
  // every submitted request has a known operation ID or a rejection.
  const bool normal_ready = PollReceipt(normal_);
  const bool shutdown_ready = PollReceipt(shutdown_);
  if (!normal_ready || !shutdown_ready || finished()) {
    return;
  }
  for (int index = 0; index < 4 && !finished(); ++index) {
    rtc_client_result_v1 result{};
    result.struct_size = sizeof(result);
    result.abi_version = RTC_CLIENT_ABI_V1;
    const auto polled = rtc_client_v1_poll_result(client_, &result);
    if (polled == RTC_CLIENT_EMPTY) {
      break;
    }
    if (polled != RTC_CLIENT_OK) {
      RecordError(RTC_CLIENT_ERROR_INTERNAL);
      RequestStop();
      break;
    }
    Complete(result);
    if (normal_.request != 0 || shutdown_.request != 0) {
      break;
    }
  }
  if (status_.phase == RuntimePhase::kRunning) {
    rtc_client_snapshot_v1 snapshot{};
    snapshot.struct_size = sizeof(snapshot);
    snapshot.abi_version = RTC_CLIENT_ABI_V1;
    if (rtc_client_v1_snapshot(client_, &snapshot) != RTC_CLIENT_OK) {
      RecordError(RTC_CLIENT_ERROR_INTERNAL);
      RequestStop();
    } else if (snapshot.phase != RTC_CLIENT_JOINED) {
      RecordError(snapshot.last_error == RTC_CLIENT_ERROR_NONE
                      ? static_cast<std::uint32_t>(RTC_CLIENT_ERROR_NETWORK)
                      : snapshot.last_error);
      if (!PauseForRetry(snapshot.transport_closed != 0))
        RequestStop();
    }
  }
}

std::optional<std::chrono::steady_clock::time_point>
SessionRuntime::recovery_deadline() const {
  const auto now = std::chrono::steady_clock::now();
  std::int64_t remaining = 0;
  if (rtc_client_v1_recovery_remaining_ms(client_, &remaining) != RTC_CLIENT_OK)
    return now;
  if (remaining < 0)
    return std::nullopt;
  return now + std::chrono::milliseconds(remaining);
}
bool SessionRuntime::finished() const {
  return status_.phase == RuntimePhase::kStopped ||
         status_.phase == RuntimePhase::kFailed;
}

rtc_client_video_snapshot_v1 SessionRuntime::video_status() const {
  rtc_client_video_snapshot_v1 value{};
  value.struct_size = sizeof(value);
  value.abi_version = RTC_CLIENT_ABI_V1;
  if (rtc_client_v1_video_snapshot(client_, &value) != RTC_CLIENT_OK)
    value.enabled = 0;
  return value;
}
bool SessionRuntime::SetVideoScene(const rtc_client_video_scene_v1& scene) {
  return !stopping_ && status_.phase == RuntimePhase::kRunning &&
         rtc_client_v1_set_video_scene(client_, &scene) == RTC_CLIENT_OK;
}

}  // namespace rtc_client::client_gateway
