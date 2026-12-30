// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_runtime.h
 *  @brief Frontend-independent session workflow using only the public C API.
 */
#ifndef RTC_RK_CLIENT_CLIENT_GATEWAY_SESSION_RUNTIME_H_
#define RTC_RK_CLIENT_CLIENT_GATEWAY_SESSION_RUNTIME_H_

#include <chrono>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>

#include "rtc_client/application/members.h"
#include "rtc_client/client_api.h"
#include "rtc_client/identity/credential.h"

namespace rtc_client::client_gateway {

enum class RuntimePhase {
  kIdle,
  kConnecting,
  kJoining,
  kRunning,
  kStopping,
  kStopped,
  kFailed
};
struct RuntimeStatus {
  RuntimePhase phase = RuntimePhase::kIdle;
  std::uint32_t error = RTC_CLIENT_ERROR_NONE;
  std::uint32_t cleanup_error = RTC_CLIENT_ERROR_NONE;
  bool transport_closed = true;
  bool gain_pending = false;
  std::uint32_t gain_error = RTC_CLIENT_ERROR_NONE;
  std::optional<double> applied_gain;
};

/** Single normal event-loop thread; no JSON signaling, media SDK or callbacks.
 * Create/Start/Tick/RequestStop can be reused by a CLI or Qt composition root.
 * Credential expiry prevents new authentication, not an established call.
 * Shutdown preserves all accepted command outcomes; credentials never escape
 * through status. Destruction is a fallback, not proof of successful cleanup.
 */
class SessionRuntime final {
 public:
  static std::unique_ptr<SessionRuntime> Create(
      const std::string& settings_json, std::string room, std::string display,
      bool allow_plaintext, bool recoverable = false);
  ~SessionRuntime();
  // Only for standalone executables. Embedded callers retain ownership.
  void GuardProcessRelease(std::chrono::milliseconds budget) {
    release_budget_ = budget;
  }
  SessionRuntime(const SessionRuntime&) = delete;
  SessionRuntime& operator=(const SessionRuntime&) = delete;
  SessionRuntime(SessionRuntime&&) = delete;
  SessionRuntime& operator=(SessionRuntime&&) = delete;

  bool Start(const identity::Credential& credential);
  void Tick();
  void RequestStop();
  bool SetOutputGain(double gain);
  RuntimeStatus status() const { return status_; }
  rtc_client_media_mode_v1 media_mode() const;
  rtc_client_media_transition_v1 media_transition() const;
  rtc_client_audio_snapshot_v1 audio_status() const;
  rtc_client_capture_snapshot_v1 capture_status() const;
  rtc_client_audio_statistics_v1 audio_statistics() const;
  application::MembersSnapshot members() const;
  rtc_client_video_snapshot_v1 video_status() const;
  bool SetVideoScene(const rtc_client_video_scene_v1& scene);
  bool finished() const;
  std::optional<std::chrono::steady_clock::time_point> recovery_deadline()
      const;

 private:
  struct Pending {
    std::uint64_t request = 0;
    std::uint64_t operation = 0;
    std::uint32_t kind = RTC_CLIENT_CONNECT;
  };
  SessionRuntime(rtc_client_v1* client, std::string room, std::string display);
  bool Submit(std::uint32_t kind, Pending& pending);
  bool PollReceipt(Pending& pending);
  void Complete(const rtc_client_result_v1& result);
  void RecordError(std::uint32_t error);

  rtc_client_v1* client_;
  const std::string room_;
  const std::string display_;
  RuntimeStatus status_;
  Pending normal_;
  Pending shutdown_;
  bool PauseForRetry(bool closed);
  std::chrono::milliseconds release_budget_{0};
  bool recoverable_ = false;
  bool stopping_ = false;
  double pending_gain_ = 0.25;
};

}  // namespace rtc_client::client_gateway
#endif  // RTC_RK_CLIENT_CLIENT_GATEWAY_SESSION_RUNTIME_H_
