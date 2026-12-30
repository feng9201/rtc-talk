// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_host.cpp
 *  @brief Serialized identity/session ownership away from the UI thread.
 */
#include "rtc_client/frontend/session_host.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <random>
#include <string>
#include <thread>
#include <utility>
#include "recovery_policy.h"
#include "rtc_client/client_gateway/session_runtime.h"
#include "rtc_client/engine/settings.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/logging/logger.h"

namespace rtc_client::frontend {
namespace gateway = client_gateway;
class FrontendSession::Impl final {
 public:
  Impl(identity::DevelopmentIdentity& identity, bool standalone)
      : identity_(identity), standalone_(standalone) {
    state_.audio.resources_closed = 1;
  }
  ~Impl() {
    Close();
    if (thread_.joinable()) {
      thread_.join();
    }
  }
  void Launch() {
    thread_ = std::thread([this] { Run(); });
  }
  bool Start(StartRequest request) {
    if (request.config_file.empty() || request.config_file.size() > 4096 ||
        request.uid.empty() || request.uid.size() > 64 ||
        request.room.empty() || request.room.size() > 64 ||
        request.display.size() > 64 ||
        request.development_auth == request.manual_credential.has_value() ||
        (request.output_gain &&
         (!std::isfinite(*request.output_gain) || *request.output_gain < 0 ||
          *request.output_gain > 1))) {
      return false;
    }
    if (request.manual_credential) {
      const auto& credential = *request.manual_credential;
      const auto remaining =
          credential.expires_at - std::chrono::steady_clock::now();
      if (credential.token.empty() || credential.token.size() > 8192 ||
          credential.token.find_first_of(" \t\r\n") != std::string::npos ||
          credential.token.find('\0') != std::string::npos ||
          remaining <= std::chrono::seconds(0) ||
          remaining > std::chrono::hours(24)) {
        return false;
      }
    }
    for (const auto* text : {&request.config_file, &request.uid, &request.room,
                             &request.display}) {
      if (text->find('\0') != std::string::npos) {
        return false;
      }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_ || busy_ ||
        state_.generation == std::numeric_limits<std::uint64_t>::max()) {
      return false;
    }
    request_ = std::move(request);
    const auto generation = state_.generation + 1;
    state_ = {};
    state_.audio.resources_closed = 1;
    state_.generation = generation;
    state_.phase = FrontendPhase::kAuthenticating;
    busy_ = true;
    stopping_.store(false);
    condition_.notify_one();
    return true;
  }
  void Stop() noexcept {
    stopping_.store(true);
    condition_.notify_one();
  }
  bool RetryNow() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_ || stopping_.load() ||
        state_.phase != FrontendPhase::kRecovering)
      return false;
    retry_now_ = true;
    condition_.notify_one();
    return true;
  }
  void Close() noexcept {
    std::lock_guard<std::mutex> lock(mutex_);
    closing_ = true;
    stopping_.store(true);
    condition_.notify_one();
  }
  FrontendSnapshot snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto state = state_;
    state.session.gain_pending =
        state.session.gain_pending || gain_request_.has_value();
    return state;
  }
  bool SetOutputGain(double gain, std::uint64_t generation) {
    if (!std::isfinite(gain) || gain < 0 || gain > 1) {
      return false;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_ || stopping_.load() || generation != state_.generation ||
        state_.phase != FrontendPhase::kSession ||
        state_.session.phase != gateway::RuntimePhase::kRunning ||
        gain_request_ || state_.session.gain_pending) {
      return false;
    }
    gain_request_ = gain;
    return true;
  }

  bool SetVideoScene(RenderScene scene, std::uint64_t generation) {
    if (!media::ValidVideoScene(scene))
      return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_ || stopping_.load() || generation != state_.generation ||
        !state_.video.enabled ||
        state_.session.phase != gateway::RuntimePhase::kRunning ||
        scene.generation != state_.video.generation ||
        scene.revision <= video_revision_)
      return false;
    video_revision_ = scene.revision;
    video_scene_ = std::move(scene);
    return true;
  }

 private:
  using Clock = std::chrono::steady_clock;
  bool BudgetExpired() {
    if (!recovery_deadline_ || Clock::now() < *recovery_deadline_)
      return false;
    std::lock_guard<std::mutex> lock(mutex_);
    state_.recovery_exhausted = true;
    state_.session.error = RTC_CLIENT_ERROR_TIMEOUT;
    state_.session.phase = gateway::RuntimePhase::kFailed;
    state_.startup_error = 0;
    return true;
  }
  std::optional<Clock::time_point> recovery_deadline_;
  bool Execute(StartRequest& request,
               std::optional<engine::SessionEngineOptions>& prepared,
               RecoveryPolicy& recovery,
               std::unique_ptr<gateway::SessionRuntime>& runtime) {
    const auto policy = request.allow_plaintext
                            ? engine::SettingsPolicy::kDevelopmentPlaintext
                            : engine::SettingsPolicy::kProduction;
    if (!prepared) {
      auto settings = engine::LoadSettings(request.config_file, policy);
      if (!settings.options) {
        CompleteStartup(1);
        return false;
      }
      if (!application::SupportedMediaPreference(
              settings.options->media_preference)) {
        CompleteStartup(5);
        return false;
      }
      if (request.output_gain) {
        if (!settings.options->audio_receive) {
          CompleteStartup(1);
          return false;
        }
        settings.options->audio_receive->gain = *request.output_gain;
      }
      if (request.video_canvas && settings.options->audio_receive)
        settings.options->video_receive = request.video_canvas;
      prepared = std::move(settings.options);
    }
    if (prepared->audio_receive) {
      std::lock_guard<std::mutex> lock(mutex_);
      if (state_.recovery_attempt != 0)
        prepared->audio_receive->gain = state_.output_gain;
      state_.capture_identity = prepared->audio_capture
                                    ? prepared->audio_capture->identity
                                    : std::string{};
      state_.output_identity = prepared->audio_receive->identity;
      state_.output_gain = prepared->audio_receive->gain;
    }
    auto encoded = engine::EncodeSettings(*prepared, policy);
    if (!encoded) {
      CompleteStartup(1);
      return false;
    }
    if (stopping_.load()) {
      return false;
    }
    if (BudgetExpired())
      return false;
    identity::IdentityResult authenticated;
    if (request.manual_credential) {
      if (request.manual_credential->expires_at <=
          std::chrono::steady_clock::now()) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.credential_required = true;
        state_.startup_error = 2;
        state_.session.error = RTC_CLIENT_ERROR_UNAUTHORIZED;
        return false;
      }
      authenticated.credential = request.manual_credential;
    } else {
      authenticated = identity_.Fetch(
          prepared->endpoint, prepared->ca_file, request.uid, request.room,
          request.allow_plaintext,
          [this] {
            return stopping_.load() ||
                   (recovery_deadline_ && Clock::now() >= *recovery_deadline_);
          },
          recovery_deadline_
              ? std::chrono::duration_cast<std::chrono::milliseconds>(
                    *recovery_deadline_ - Clock::now())
              : std::chrono::milliseconds(5000));
    }
    if (BudgetExpired())
      return false;
    if (!authenticated.credential) {
      if (!stopping_.load()) {
        CompleteStartup(2);
      }
      const bool transient =
          authenticated.error == identity::IdentityError::kNetwork;
      if (transient) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.session.error = RTC_CLIENT_ERROR_NETWORK;
      }
      return transient;
    }
    if (stopping_.load()) {
      return false;
    }
    if (!runtime)
      runtime = gateway::SessionRuntime::Create(
          *encoded, request.room, request.display, request.allow_plaintext,
          request.automatic_recovery);
    if (runtime && standalone_)
      runtime->GuardProcessRelease(prepared->control.shutdown_timeout +
                                   std::chrono::seconds(3));
    if (!runtime || !runtime->Start(*authenticated.credential)) {
      CompleteStartup(3);
      return false;
    }
    authenticated.credential.reset();
    while (!runtime->finished()) {
      if (stopping_.load() ||
          (recovery_deadline_ && Clock::now() >= *recovery_deadline_)) {
        runtime->RequestStop();
      }
      std::optional<double> gain;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        gain.swap(gain_request_);
        if (gain) {
          state_.session.gain_pending = true;
        }
      }
      if (gain) {
        runtime->SetOutputGain(*gain);
      }
      std::optional<RenderScene> scene;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        scene = video_scene_;
      }
      if (scene) {
        rtc_client_video_scene_v1 input{};
        input.struct_size = sizeof(input);
        input.abi_version = RTC_CLIENT_ABI_V1;
        input.generation = scene->generation;
        input.revision = scene->revision;
        input.count = static_cast<std::uint32_t>(scene->views.size());
        for (std::size_t i = 0; i < scene->views.size(); ++i) {
          const auto& view = scene->views[i];
          auto text = [](const std::string& value) {
            return rtc_client_text_v1{value.data(),
                                      static_cast<std::uint32_t>(value.size())};
          };
          input.views[i] = {view.id,
                            view.rect.x,
                            view.rect.y,
                            view.rect.width,
                            view.rect.height,
                            text(view.mid),
                            text(view.producer_id),
                            text(view.uid)};
        }
        if (runtime->SetVideoScene(input)) {
          std::lock_guard<std::mutex> lock(mutex_);
          if (video_scene_ && video_scene_->revision == scene->revision)
            video_scene_.reset();
        }
      }
      runtime->Tick();
      if (runtime->status().phase == gateway::RuntimePhase::kRunning) {
        recovery_deadline_.reset();
        recovery.Running(Clock::now());
      } else
        recovery.Disconnected();
      {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.phase = FrontendPhase::kSession;
        state_.session = runtime->status();
        if (state_.session.phase == gateway::RuntimePhase::kRunning)
          state_.recovery_attempt = recovery.attempt();
        if (state_.session.applied_gain) {
          state_.output_gain = *state_.session.applied_gain;
        }
        state_.media_mode = runtime->media_mode();
        state_.media_transition = runtime->media_transition();
        state_.audio = runtime->audio_status();
        state_.capture = runtime->capture_status();
        state_.statistics = runtime->audio_statistics();
        state_.video = runtime->video_status();
        state_.members = runtime->members();
      }
      // A fixed bounded wait also avoids spinning while Stop remains latched.
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto result = runtime->status();
    if (!stopping_.load() &&
        (result.error == RTC_CLIENT_ERROR_NONE ||
         RecoveryPolicy::Transient(result.error)) &&
        BudgetExpired())
      return false;
    // Keep the engine and its in-memory session binding across attempts.
    // The owner destroys it on cancellation, terminal failure or exhaustion.
    return RecoveryPolicy::Transient(result.error) &&
           result.cleanup_error == 0 && result.transport_closed;
  }
  void ClearMediaLocked() {
    // The existing media owner may still be alive during signaling recovery.
    if (state_.audio.resources_closed) {
      state_.audio = {};
      const auto capture_error = state_.capture.error;
      state_.capture = {};
      state_.capture.error = capture_error;
      state_.capture.resources_closed = 1;
      state_.audio.resources_closed = 1;
    }
    state_.media_mode = {};
    state_.media_transition = {};
    state_.statistics = {};
    state_.video = {};
    state_.members = {};
    video_scene_.reset();
    video_revision_ = 0;
    gain_request_.reset();
    state_.session.gain_pending = false;
  }
  bool WaitRecovery(std::chrono::milliseconds delay, unsigned attempt) {
    const auto deadline = std::chrono::steady_clock::now() + delay;
    std::unique_lock<std::mutex> lock(mutex_);
    ClearMediaLocked();
    state_.phase = FrontendPhase::kRecovering;
    state_.recovery_attempt = attempt;
    state_.recovery_error = state_.session.error;
    retry_now_ = false;
    logging::Emit(logging::Level::kWarning, "session.recovery_wait",
                  {{"retry", attempt},
                   {"elapsed_ms", delay.count()},
                   {"code", state_.recovery_error}});
    while (!stopping_.load() && !retry_now_) {
      const auto remaining =
          std::chrono::duration_cast<std::chrono::milliseconds>(
              deadline - std::chrono::steady_clock::now());
      if (remaining.count() <= 0)
        break;
      state_.retry_in_ms = static_cast<std::uint32_t>(remaining.count());
      condition_.wait_for(lock,
                          std::min(remaining, std::chrono::milliseconds(100)),
                          [this] { return stopping_.load() || retry_now_; });
    }
    state_.retry_in_ms = 0;
    if (stopping_.load())
      return false;
    if (state_.generation == std::numeric_limits<std::uint64_t>::max()) {
      state_.startup_error = 4;
      return false;
    }
    ++state_.generation;
    state_.startup_error = 0;
    state_.session = {};
    state_.phase = FrontendPhase::kAuthenticating;
    return true;
  }
  void ExecuteRecovering(StartRequest& request) {
    recovery_deadline_.reset();
    RecoveryPolicy recovery;
    std::optional<engine::SessionEngineOptions> prepared;
    std::minstd_rand random(static_cast<unsigned>(
        std::chrono::steady_clock::now().time_since_epoch().count()));
    std::unique_ptr<gateway::SessionRuntime> runtime;
    while (Execute(request, prepared, recovery, runtime)) {
      if (stopping_.load() || !request.automatic_recovery)
        return;
      if (runtime && !recovery_deadline_)
        recovery_deadline_ = runtime->recovery_deadline();
      if (BudgetExpired())
        return;
      auto delay = recovery.Next(random());
      if (!delay) {
        std::lock_guard<std::mutex> lock(mutex_);
        state_.recovery_exhausted = true;
        return;
      }
      if (recovery_deadline_) {
        const auto remaining =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                *recovery_deadline_ - Clock::now());
        *delay = std::min(*delay, remaining / 2);
      }
      if (!WaitRecovery(*delay, recovery.attempt()))
        return;
    }
  }
  void CompleteStartup(std::uint32_t error) {
    std::lock_guard<std::mutex> lock(mutex_);
    state_.startup_error = error;
  }
  void Run() {
    for (;;) {
      std::unique_lock<std::mutex> lock(mutex_);
      condition_.wait(lock,
                      [this] { return closing_ || request_.has_value(); });
      if (!request_) {
        state_.closed = true;
        return;
      }
      auto request = std::move(*request_);
      request_.reset();
      lock.unlock();
      try {
        ExecuteRecovering(request);
      } catch (...) {
        CompleteStartup(4);
      }
      lock.lock();
      if (stopping_.load() && state_.session.transport_closed &&
          state_.session.cleanup_error == RTC_CLIENT_ERROR_NONE) {
        state_.session.phase = gateway::RuntimePhase::kStopped;
        state_.session.error = RTC_CLIENT_ERROR_NONE;
        state_.startup_error = 0;
      }
      state_.phase = FrontendPhase::kFinished;
      if (gain_request_) {
        state_.session.gain_error = RTC_CLIENT_ERROR_CANCELLED;
        gain_request_.reset();
      }
      state_.session.gain_pending = false;
      const auto capture_error = state_.capture.error;
      state_.capture = {};
      state_.capture.error = capture_error;
      state_.capture.resources_closed = 1;
      state_.audio.resources_closed = 1;
      state_.audio.playing = state_.audio.recording =
          state_.audio.audio_tracks = 0;
      state_.media_mode.actual = RTC_CLIENT_MODE_UNKNOWN;
      state_.media_transition = {};
      state_.statistics = {};
      state_.video = {};
      video_scene_.reset();
      video_revision_ = 0;
      state_.members.ready = false;
      state_.members.members.clear();
      busy_ = false;
      if (closing_) {
        state_.closed = true;
        return;
      }
    }
  }
  identity::DevelopmentIdentity& identity_;
  const bool standalone_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::optional<StartRequest> request_;
  std::optional<double> gain_request_;
  std::optional<RenderScene> video_scene_;
  std::uint64_t video_revision_ = 0;
  FrontendSnapshot state_;
  std::atomic<bool> stopping_{false};
  bool closing_ = false;
  bool busy_ = false;
  bool retry_now_ = false;
  std::thread thread_;
};
std::unique_ptr<FrontendSession> FrontendSession::Create(
    identity::DevelopmentIdentity& identity, bool standalone) {
  try {
    auto impl = std::make_unique<Impl>(identity, standalone);
    impl->Launch();
    return std::unique_ptr<FrontendSession>(
        new FrontendSession(std::move(impl)));
  } catch (...) {
    return nullptr;
  }
}
FrontendSession::FrontendSession(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
FrontendSession::~FrontendSession() = default;
bool FrontendSession::Start(StartRequest request) {
  return impl_->Start(std::move(request));
}
bool FrontendSession::RetryNow() {
  return impl_->RetryNow();
}
void FrontendSession::Stop() noexcept {
  impl_->Stop();
}
bool FrontendSession::SetOutputGain(double gain, std::uint64_t generation) {
  return impl_->SetOutputGain(gain, generation);
}
void FrontendSession::Close() noexcept {
  impl_->Close();
}
FrontendSnapshot FrontendSession::snapshot() const {
  return impl_->snapshot();
}
bool FrontendSession::SetVideoScene(RenderScene scene,
                                    std::uint64_t generation) {
  return impl_->SetVideoScene(std::move(scene), generation);
}
}  // namespace rtc_client::frontend
