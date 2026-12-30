// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_engine.h
 *  @brief Thread-safe session facade; owns one control executor and real
 * WS/RPC.
 */
#ifndef RTC_RK_CLIENT_ENGINE_SESSION_ENGINE_H_
#define RTC_RK_CLIENT_ENGINE_SESSION_ENGINE_H_

#include <chrono>
#include <cstddef>
#include <future>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "rtc_client/application/credentials.h"
#include "rtc_client/application/media_mode.h"
#include "rtc_client/application/members.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/application/session_controller.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/media/receiver.h"

namespace rtc_client::engine {

struct SessionEngineOptions {
  std::string endpoint;
  application::MediaPreference media_preference =
      application::MediaPreference::kAuto;
  std::string ca_file;
  bool development_allow_ws =
      false;  // Explicit test use; never verify-off TLS.
  std::size_t command_capacity = 64;
  std::chrono::milliseconds tick_interval{10};
  application::SessionControllerOptions control;
  std::optional<media::OutputProfile> audio_receive;
  std::optional<WaylandCanvas> video_receive = std::nullopt;
  std::optional<media::CaptureProfile> audio_capture = std::nullopt;
  // Explicit internal backend qualification, not a persisted user option.
  bool automatic_media = application::P2pReceiveAvailable();
  // Only for an owner that reuses this engine during bounded reconnects.
  bool resume_session = false;
};

/**
 * Public calls are thread-safe while the owner retains the object. Accepted
 * operations finish through TakeResults; a ready submission is NOT success.
 * Destruction requests shutdown and joins; never destroy from TokenProvider.
 * Optional media uses the injected qualified backend. Explicit local capture
 * does not enable an audio sender.
 * This internal C++ facade is not a public stable ABI.
 */
class SessionEngine final {
 public:
  static std::unique_ptr<SessionEngine> Create(
      SessionEngineOptions options,
      std::shared_ptr<const application::TokenProvider> credentials,
      media::ReceiverFactory receiver_factory = {});
  ~SessionEngine();
  SessionEngine(const SessionEngine&) = delete;
  SessionEngine& operator=(const SessionEngine&) = delete;
  SessionEngine(SessionEngine&&) = delete;
  SessionEngine& operator=(SessionEngine&&) = delete;

  std::shared_future<application::Submission> Submit(
      application::SessionCommand command);
  application::SessionSnapshot snapshot() const;
  std::optional<application::ControlTime> recovery_deadline() const;
  media::ReceiveStatus audio_status() const;
  application::MembersSnapshot members() const;
  application::MediaModeSnapshot media_mode() const;
  std::vector<application::OperationCompleted> TakeResults();
  // Latest desired scene mailbox; acceptance is not a presentation ack.
  bool SetVideoScene(RenderScene scene);
  void SafetyMute() noexcept;

 private:
  // Private implementation keeps Asio/thread/transport details out of the API.
  class Impl;
  explicit SessionEngine(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};

}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_SESSION_ENGINE_H_
