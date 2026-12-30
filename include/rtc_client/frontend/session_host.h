// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_host.h
 *  @brief Nonblocking frontend admission and a typed, non-secret state mailbox.
 */
#ifndef RTC_RK_CLIENT_FRONTEND_SESSION_HOST_H_
#define RTC_RK_CLIENT_FRONTEND_SESSION_HOST_H_
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include "rtc_client/application/members.h"
#include "rtc_client/client_api.h"
#include "rtc_client/client_gateway/session_runtime.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/media/video_receive.h"

namespace rtc_client::frontend {
enum class FrontendPhase {
  kIdle,
  kAuthenticating,
  kSession,
  kFinished,
  kRecovering
};
struct StartRequest {
  std::string config_file;
  std::string uid;
  std::string room;
  std::string display;
  bool development_auth = false;
  bool allow_plaintext = false;
  std::optional<double> output_gain;
  std::optional<WaylandCanvas> video_canvas = std::nullopt;
  std::optional<identity::Credential> manual_credential = std::nullopt;
  bool automatic_recovery = true;
};
struct FrontendSnapshot {
  std::uint64_t generation = 0;
  FrontendPhase phase = FrontendPhase::kIdle;
  client_gateway::RuntimeStatus session;
  rtc_client_media_mode_v1 media_mode{};
  rtc_client_media_transition_v1 media_transition{};
  rtc_client_audio_snapshot_v1 audio{};
  rtc_client_capture_snapshot_v1 capture{};
  rtc_client_audio_statistics_v1 statistics{};
  application::MembersSnapshot members;
  rtc_client_video_snapshot_v1 video{};
  std::uint32_t startup_error =
      0;  // 1 config, 2 auth, 3 runtime, 4 internal, 5 unsupported mode.
  std::string output_identity;
  std::string capture_identity;
  double output_gain = 0;
  std::uint32_t recovery_attempt = 0, retry_in_ms = 0, recovery_error = 0;
  bool recovery_exhausted = false, credential_required = false;
  bool closed = false;  // Runtime released, owner thread is returning.
};
/** Identity must be initialized before Qt/workers and outlive this object.
 * No other caller may Fetch concurrently. All methods except destruction are
 * thread-safe; destruction requests Close and joins. Never destroy on worker.
 */
class FrontendSession final {
 public:
  static std::unique_ptr<FrontendSession> Create(
      identity::DevelopmentIdentity& identity, bool standalone = false);
  ~FrontendSession();
  FrontendSession(const FrontendSession&) = delete;
  FrontendSession& operator=(const FrontendSession&) = delete;
  FrontendSession(FrontendSession&&) = delete;
  FrontendSession& operator=(FrontendSession&&) = delete;
  bool Start(StartRequest request);
  void Stop() noexcept;
  bool RetryNow();
  bool SetOutputGain(double gain, std::uint64_t generation);
  bool SetVideoScene(RenderScene scene, std::uint64_t generation);
  void Close() noexcept;
  FrontendSnapshot snapshot() const;

 private:
  class Impl;
  explicit FrontendSession(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client::frontend
#endif  // RTC_RK_CLIENT_FRONTEND_SESSION_HOST_H_
