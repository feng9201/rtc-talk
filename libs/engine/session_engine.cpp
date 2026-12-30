// Copyright (c) 2026 rtc-rk-win contributors.
/** @file session_engine.cpp
 *  @brief Bounded thread-safe command facade and one owned control executor.
 */

#include "rtc_client/engine/session_engine.h"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <deque>
#include <exception>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <asio/io_context.hpp>
#include <asio/post.hpp>
#include <asio/steady_timer.hpp>

#include "talk_session_port.h"
#include "rtc_client/application/credentials.h"
#include "rtc_client/application/session_contracts.h"
#include "rtc_client/application/session_controller.h"
#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/media/receive_worker.h"
#include "rtc_client/media/receiver.h"
#include "rtc_client/signaling/transport.h"

namespace rtc_client::engine {
namespace app = application;
using Clock = std::chrono::steady_clock;
namespace {
std::shared_future<app::Submission> Rejected(app::ErrorCode error) {
  std::promise<app::Submission> promise;
  promise.set_value({0, error});
  return promise.get_future().share();
}

bool BoundedCommand(const app::SessionCommand& command) {
  if (command.valueless_by_exception()) {
    return false;
  }
  if (const auto* connect = std::get_if<app::Connect>(&command)) {
    return connect->endpoint.size() <= 2048;
  }
  if (const auto* join = std::get_if<app::JoinRoom>(&command)) {
    return join->room_id.size() <= 64 && join->display.size() <= 64;
  }
  return true;
}
}  // namespace

/** Owns all executor-confined objects until the runner has exited and joined.
 */
class SessionEngine::Impl final {
 public:
  Impl(SessionEngineOptions options,
       std::shared_ptr<const app::TokenProvider> credentials,
       media::ReceiverFactory receiver_factory)
      : options_(std::move(options)),
        gate_(std::make_shared<MicrophoneGate>()),
        port_(
            io_, options_, std::move(credentials), gate_,
            [this](app::ActionTicket ticket, app::ErrorCode error) {
              controller_->Complete(ticket, error, Clock::now());
              Publish();
            },
            [this](std::uint64_t generation, app::ErrorCode error) {
              controller_->TransportClosed(generation, error);
              Publish();
            },
            std::move(receiver_factory)),
        controller_(
            app::SessionController::Create(port_, gate_, options_.control)),
        timer_(io_) {
    results_.reserve(options_.control.result_capacity + 1);
  }

  ~Impl() {
    gate_->Close();
    if (thread_.joinable()) {
      if (thread_.get_id() == std::this_thread::get_id()) {
        std::terminate();  // Violates provider/composition-root lifetime
                           // contract.
      }
      Submit(app::Shutdown{});
      thread_.join();
    }
  }

  bool Start() {
    if (!controller_ || !port_.valid()) {
      return false;
    }
    ScheduleTick();
    thread_ = std::thread([this] { io_.run(); });
    return true;
  }

  std::shared_future<app::Submission> Submit(app::SessionCommand command) {
    if (!BoundedCommand(command)) {
      return Rejected(app::ErrorCode::kInvalidArgument);
    }
    const bool shutdown = std::holds_alternative<app::Shutdown>(command);
    if (shutdown || std::holds_alternative<app::Disconnect>(command)) {
      gate_->Close();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (shutdown && shutdown_receipt_.valid()) {
      return shutdown_receipt_;
    }
    if (stopped_ || closing_requested_) {
      return Rejected(app::ErrorCode::kStopped);
    }
    if (!shutdown && commands_.size() >= options_.command_capacity) {
      return Rejected(app::ErrorCode::kCapacity);
    }
    Envelope envelope{std::move(command), {}};
    auto receipt = envelope.promise.get_future().share();
    if (shutdown) {
      shutdown_receipt_ = receipt;
      closing_requested_ = true;
      shutdown_ = std::move(envelope);
    } else {
      commands_.push_back(std::move(envelope));
    }
    if (!wake_scheduled_) {
      try {
        asio::post(io_, [this] { Drain(); });
      } catch (...) {
        // Preserve submission atomicity if the executor cannot allocate its
        // wakeup. No command may later execute after its caller saw failure.
        if (shutdown) {
          shutdown_.reset();
          shutdown_receipt_ = {};
          closing_requested_ = false;
        } else {
          commands_.pop_back();
        }
        throw;  // Allocation boundary is converted by the public C facade.
      }
      wake_scheduled_ = true;
    }
    return receipt;
  }

  app::SessionSnapshot snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return snapshot_;
  }
  app::MediaModeSnapshot media_mode() const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto result = media_mode_;
    result.preference = options_.media_preference;
    result.p2p_supported = app::P2pReceiveAvailable();
    result.automatic_supported =
        options_.automatic_media && options_.audio_receive.has_value() &&
        options_.media_preference == app::MediaPreference::kAuto;
    return result;
  }
  app::MembersSnapshot members() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return members_;
  }
  std::optional<app::ControlTime> recovery_deadline() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return recovery_deadline_;
  }
  media::ReceiveStatus audio_status() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return audio_status_;
  }

  std::vector<app::OperationCompleted> TakeResults() {
    std::vector<app::OperationCompleted> results;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      results.swap(results_);
    }
    for (const auto& result : results) {
      if (result.command != app::CommandKind::kShutdown) {
        normal_reserved_.fetch_sub(1);
      }
    }
    return results;
  }

  bool SetVideoScene(RenderScene scene) {
    if (!media::ValidVideoScene(scene))
      return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopped_ || closing_requested_ ||
        snapshot_.phase != app::SessionPhase::kJoined ||
        !audio_status_.backend.video.enabled ||
        scene.generation != audio_status_.generation ||
        scene.revision <= video_revision_)
      return false;
    video_revision_ = scene.revision;
    video_scene_ = std::move(scene);
    return true;
  }
  void SafetyMute() noexcept { gate_->Close(); }

 private:
  struct Envelope {
    app::SessionCommand command;
    std::promise<app::Submission> promise;
  };

  void Drain() {
    std::deque<Envelope> commands;
    std::optional<Envelope> shutdown;
    bool closing = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      commands.swap(commands_);
      shutdown.swap(shutdown_);
      closing = closing_requested_;
      wake_scheduled_ = false;
    }
    if (shutdown) {
      Dispatch(std::move(*shutdown));
    }
    for (auto& envelope : commands) {
      if (closing) {
        envelope.promise.set_value({0, app::ErrorCode::kStopped});
      } else {
        Dispatch(std::move(envelope));
      }
    }
    Publish();
  }

  void Dispatch(Envelope envelope) {
    const bool shutdown =
        std::holds_alternative<app::Shutdown>(envelope.command);
    if (!shutdown &&
        normal_reserved_.load() >= options_.control.result_capacity) {
      envelope.promise.set_value({0, app::ErrorCode::kCapacity});
      return;
    }
    if (const auto* connect = std::get_if<app::Connect>(&envelope.command)) {
      if (connect->endpoint != options_.endpoint) {
        envelope.promise.set_value({0, app::ErrorCode::kConfiguration});
        return;
      }
    }
    const auto result =
        controller_->Submit(std::move(envelope.command), Clock::now());
    if (result.operation_id != 0 && !result.reused && !shutdown) {
      normal_reserved_.fetch_add(1);
    }
    envelope.promise.set_value(result);
  }

  void Publish() {
    const auto current = controller_->snapshot();
    auto completed = controller_->TakeResults();
    const bool stopped =
        current.shutdown_requested && current.active_operation == 0;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      snapshot_ = current;
      recovery_deadline_ = port_.recovery_deadline();
      media_mode_ = port_.transition();
      media_mode_.revision = current.revision;
      media_mode_.generation = current.generation;
      media_mode_.preference = options_.media_preference;
      media_mode_.p2p_supported = app::P2pReceiveAvailable();
      media_mode_.actual = current.phase == app::SessionPhase::kJoined
                               ? port_.media_mode()
                               : app::MediaMode::kUnknown;
      members_ = port_.members();
      if (current.phase != app::SessionPhase::kJoined) {
        members_.ready = false;
        members_.members.clear();
      }
      const auto media = port_.audio_status();
      if (media.generation != audio_status_.generation) {
        video_revision_ = 0;
        video_scene_.reset();
      }
      audio_status_ = media;
      results_.insert(results_.end(), completed.begin(), completed.end());
      if (stopped) {
        stopped_ = true;
        for (auto& envelope : commands_) {
          envelope.promise.set_value({0, app::ErrorCode::kStopped});
        }
        commands_.clear();
        if (shutdown_) {
          shutdown_->promise.set_value({0, app::ErrorCode::kStopped});
          shutdown_.reset();
        }
      }
    }
    if (stopped) {
      gate_->Close();
      port_.StopTimers();
      timer_.cancel();
      io_.stop();
    }
  }

  void ScheduleTick() {
    timer_.expires_after(options_.tick_interval);
    timer_.async_wait([this](const asio::error_code& error) {
      if (!error) {
        // The controller's deadline wins over a late RPC callback.
        controller_->Tick(Clock::now());
        {
          std::lock_guard<std::mutex> lock(mutex_);
          if (controller_->snapshot().phase != app::SessionPhase::kJoined) {
            video_scene_.reset();
            video_revision_ = 0;
          } else if (video_scene_ && port_.SetVideoScene(*video_scene_)) {
            video_scene_.reset();
          }
        }
        port_.Tick(Clock::now());
        Publish();
        if (!io_.stopped()) {
          ScheduleTick();
        }
      }
    });
  }

  const SessionEngineOptions options_;
  asio::io_context io_{1};
  const std::shared_ptr<MicrophoneGate> gate_;
  TalkSessionPort port_;
  std::unique_ptr<app::SessionController> controller_;
  asio::steady_timer timer_;
  mutable std::mutex mutex_;
  std::deque<Envelope> commands_;
  std::optional<Envelope> shutdown_;
  std::shared_future<app::Submission> shutdown_receipt_;
  app::SessionSnapshot snapshot_;
  std::optional<app::ControlTime> recovery_deadline_;
  app::MediaModeSnapshot media_mode_;
  app::MembersSnapshot members_;
  media::ReceiveStatus audio_status_;
  std::optional<RenderScene> video_scene_;
  std::uint64_t video_revision_ = 0;
  std::vector<app::OperationCompleted> results_;
  std::atomic<std::size_t> normal_reserved_{0};
  bool closing_requested_ = false;
  bool stopped_ = false;
  bool wake_scheduled_ = false;
  std::thread thread_;
};

std::unique_ptr<SessionEngine> SessionEngine::Create(
    SessionEngineOptions options,
    std::shared_ptr<const app::TokenProvider> credentials,
    media::ReceiverFactory receiver_factory) {
  TransportOptions transport;
  transport.url = options.endpoint;
  transport.ca_file = options.ca_file;
  transport.development_allow_ws = options.development_allow_ws;
  transport.connect_timeout = options.control.action_timeout;
  // Public creation retains its capability gate. The injected internal engine
  // can exercise strict P2P only with an actual receive backend/profile.
  if ((!app::SupportedMediaPreference(options.media_preference) &&
       !(options.media_preference == app::MediaPreference::kP2p &&
         options.audio_receive && receiver_factory)) ||
      (options.media_preference == app::MediaPreference::kP2p &&
       (!options.audio_receive || !receiver_factory)) ||
      !credentials || !WsTransport::ValidOptions(transport) ||
      (options.audio_receive &&
       (!receiver_factory ||
        !media::ValidReceiverOptions({*options.audio_receive,
                                      {},
                                      options.video_receive,
                                      1,
                                      options.audio_capture}))) ||
      (options.video_receive && !options.audio_receive) ||
      (options.audio_capture && !options.audio_receive) ||
      options.command_capacity == 0 || options.command_capacity > 4096 ||
      options.tick_interval.count() <= 0 ||
      options.tick_interval > std::chrono::milliseconds(100)) {
    return nullptr;
  }
  try {
    auto impl =
        std::make_unique<Impl>(std::move(options), std::move(credentials),
                               std::move(receiver_factory));
    if (!impl->Start()) {
      return nullptr;
    }
    return std::unique_ptr<SessionEngine>(new SessionEngine(std::move(impl)));
  } catch (...) {
    // Allocation/Asio/thread-start boundary, never an ordinary business branch.
    return nullptr;
  }
}

SessionEngine::SessionEngine(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
SessionEngine::~SessionEngine() = default;
std::shared_future<app::Submission> SessionEngine::Submit(
    app::SessionCommand command) {
  return impl_->Submit(std::move(command));
}
app::MediaModeSnapshot SessionEngine::media_mode() const {
  return impl_->media_mode();
}
app::SessionSnapshot SessionEngine::snapshot() const {
  return impl_->snapshot();
}
app::MembersSnapshot SessionEngine::members() const {
  return impl_->members();
}
std::optional<app::ControlTime> SessionEngine::recovery_deadline() const {
  return impl_->recovery_deadline();
}
media::ReceiveStatus SessionEngine::audio_status() const {
  return impl_->audio_status();
}
std::vector<app::OperationCompleted> SessionEngine::TakeResults() {
  return impl_->TakeResults();
}
void SessionEngine::SafetyMute() noexcept {
  impl_->SafetyMute();
}

bool SessionEngine::SetVideoScene(RenderScene scene) {
  return impl_->SetVideoScene(std::move(scene));
}

}  // namespace rtc_client::engine
