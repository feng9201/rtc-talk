// Copyright (c) 2026 rtc-rk-win contributors.
/** @file render_worker.cpp
 *  @brief Latest-frame routing with generation and producer identity barriers.
 */
#include "rtc_client/video/render_worker.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <utility>
#if defined(RTC_VIDEO_STARTUP_TRACE)
#include "rtc_client/logging/video_startup.h"
#endif
namespace rtc_client {
namespace {
bool SameSource(const RenderView& left, const RenderView& right) {
  return left.id == right.id && left.mid == right.mid &&
         left.uid == right.uid && left.producer_id == right.producer_id;
}
bool SameView(const RenderView& left, const RenderView& right) {
  return SameSource(left, right) && left.rect.x == right.rect.x &&
         left.rect.y == right.rect.y && left.rect.width == right.rect.width &&
         left.rect.height == right.rect.height;
}
bool ValidScene(const RenderScene& scene) {
  if (scene.generation == 0 || scene.revision == 0 || scene.views.size() > 4)
    return false;
  for (std::size_t i = 0; i < scene.views.size(); ++i) {
    const auto& view = scene.views[i];
    if (view.id == 0 || view.id > 4 || view.rect.x < 0 || view.rect.y < 0 ||
        view.rect.width <= 0 || view.rect.height <= 0)
      return false;
    for (const auto* identity : {&view.mid, &view.uid, &view.producer_id}) {
      if (identity->empty() || identity->size() > 256 ||
          std::any_of(identity->begin(), identity->end(),
                      [](unsigned char c) { return c < 0x20 || c == 0x7f; }))
        return false;
    }
    for (std::size_t j = 0; j < i; ++j) {
      const auto& other = scene.views[j];
      if (other.id == view.id || other.mid == view.mid ||
          other.producer_id == view.producer_id)
        return false;
    }
  }
  return true;
}
}  // namespace
class RenderWorker::Impl final {
 public:
  Impl(std::uint64_t generation, RenderPortFactory factory)
      : factory_(std::move(factory)) {
    state_.generation = generation;
    state_.presenter.status = PresentStatus::kPending;
  }
  ~Impl() {
    Close();
    if (thread_.joinable())
      thread_.join();
  }
  void Start() {
    thread_ = std::thread([this] { Run(); });
  }
  bool SetScene(RenderScene scene) {
    if (!ValidScene(scene))
      return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_ || state_.closed || scene.generation != state_.generation ||
        scene.revision <= scene_.revision)
      return false;
    scene_ = std::move(scene);
#if defined(RTC_VIDEO_STARTUP_TRACE)
    traced_frames_ = {};
#endif
    frames_ = {};
    state_.views = {};
    state_.revision = scene_.revision;
    condition_.notify_one();
    return true;
  }
  bool Submit(std::uint64_t revision, const RenderView& source,
              std::shared_ptr<const DecodedFrame> frame) {
    if (!frame)
      return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (closing_ || state_.closed || revision == 0 ||
        revision != scene_.revision)
      return false;
    const auto view = std::find_if(
        scene_.views.begin(), scene_.views.end(),
        [&](const auto& entry) { return SameSource(entry, source); });
    if (view == scene_.views.end())
      return false;
#if defined(RTC_VIDEO_STARTUP_TRACE)
    if (!traced_frames_[view->id - 1]) {
      traced_frames_[view->id - 1] = true;
      logging::EmitVideoStage(logging::VideoStage::kFrameReady,
                              scene_.generation, revision, view->id, view->mid,
                              0, frame->description().rtp_timestamp);
    }
#endif
    auto& slot = frames_[view->id - 1];
    if (slot)
      ++state_.replaced;
    slot = std::move(frame);
    condition_.notify_one();
    return true;
  }
  void Close() {
    std::lock_guard<std::mutex> lock(mutex_);
    closing_ = true;
    frames_ = {};
    state_.views = {};
    condition_.notify_one();
  }
  RenderSnapshot snapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return state_;
  }

 private:
  void Run() noexcept {
    std::unique_ptr<RenderPort> port;
    PresentStatus error = PresentStatus::kOk;
    PresenterSnapshot final_state;
    try {
      port = factory_(&error);
      if (!port && error == PresentStatus::kOk)
        error = PresentStatus::kConnection;
      RenderScene applied;
      std::size_t next_view = 0;
#if defined(RTC_VIDEO_STARTUP_TRACE)
      std::array<bool, 4> traced_presented{};
#endif
      while (port && error == PresentStatus::kOk) {
        RenderScene current;
        std::array<std::shared_ptr<const DecodedFrame>, 4> frames;
        {
          std::unique_lock<std::mutex> lock(mutex_);
          condition_.wait_for(
              lock, std::chrono::milliseconds(2), [this, &applied] {
                return closing_ || scene_.revision != applied.revision ||
                       std::any_of(
                           frames_.begin(), frames_.end(),
                           [](const auto& frame) { return frame != nullptr; });
              });
          if (closing_)
            break;
          current = scene_;
          frames.swap(frames_);
        }
        if (current.revision != applied.revision) {
#if defined(RTC_VIDEO_STARTUP_TRACE)
          traced_presented = {};
#endif
          for (const auto& view : applied.views) {
            if (current.generation == applied.generation &&
                std::any_of(
                    current.views.begin(), current.views.end(),
                    [&](const auto& next) { return SameSource(view, next); })) {
              continue;
            }
            error = port->Hide(view.id);
            if (error != PresentStatus::kOk)
              break;
          }
          for (const auto& view : current.views) {
            if (current.generation == applied.generation &&
                std::any_of(applied.views.begin(), applied.views.end(),
                            [&](const auto& previous) {
                              return SameView(previous, view);
                            })) {
              continue;
            }
            if (error != PresentStatus::kOk)
              break;
            error = port->SetView(view, current.generation);
          }
          applied = current;
        }
        const auto start = next_view;
        for (std::size_t offset = 0; offset < applied.views.size(); ++offset) {
          const auto index = (start + offset) % applied.views.size();
          const auto& view = applied.views[index];
          if (error != PresentStatus::kOk)
            break;
          auto& frame = frames[view.id - 1];
          if (!frame)
            continue;
          const auto submitted = port->Submit(view.id, std::move(frame));
          if (submitted == PresentStatus::kOk ||
              submitted == PresentStatus::kPending)
            next_view = (index + 1) % applied.views.size();
          if (submitted != PresentStatus::kOk &&
              submitted != PresentStatus::kPending &&
              submitted != PresentStatus::kCapacity)
            error = submitted;
        }
        if (error == PresentStatus::kOk)
          error = port->Pump();
        const auto presented = port->snapshot();
        std::array<RenderViewState, 4> views{};
        for (std::size_t i = 0; i < applied.views.size(); ++i) {
          const auto id = applied.views[i].id;
          views[i] = {id, port->committed(id)};
#if defined(RTC_VIDEO_STARTUP_TRACE)
          if (views[i].committed && !traced_presented[id - 1]) {
            traced_presented[id - 1] = true;
            logging::EmitVideoStage(logging::VideoStage::kPresented,
                                    applied.generation, applied.revision, id,
                                    applied.views[i].mid);
          }
#endif
        }
        std::lock_guard<std::mutex> lock(mutex_);
        state_.presenter = presented;
        if (!closing_ && applied.revision == scene_.revision &&
            error == PresentStatus::kOk) {
          state_.views = views;
          state_.applied_revision = applied.revision;
        }
      }
    } catch (...) {
      error = PresentStatus::kConnection;
    }
    // Teardown is outside the control mutex. closed is published only AFTER
    // port destruction, including disconnect-before-release on failed drain.
    if (port) {
      try {
        const auto drained = port->Close();
        final_state = port->snapshot();
        if (error == PresentStatus::kOk)
          error = drained;
      } catch (...) {
        error = PresentStatus::kConnection;
      }
      port.reset();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    frames_ = {};
    state_.views = {};
    state_.presenter = final_state;
    state_.presenter.status = error;
    state_.closed = true;
  }
  RenderPortFactory factory_;
  mutable std::mutex mutex_;
  std::condition_variable condition_;
  std::thread thread_;
  RenderScene scene_;
  std::array<std::shared_ptr<const DecodedFrame>, 4> frames_{};
  RenderSnapshot state_;
#if defined(RTC_VIDEO_STARTUP_TRACE)
  std::array<bool, 4> traced_frames_{};
#endif
  bool closing_ = false;
};
std::unique_ptr<RenderWorker> RenderWorker::Create(std::uint64_t generation,
                                                   RenderPortFactory factory) {
  if (generation == 0 || !factory)
    return nullptr;
  auto impl = std::make_unique<Impl>(generation, std::move(factory));
  impl->Start();
  return std::unique_ptr<RenderWorker>(new RenderWorker(std::move(impl)));
}
RenderWorker::RenderWorker(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
RenderWorker::~RenderWorker() = default;
bool RenderWorker::SetScene(RenderScene scene) {
  return impl_->SetScene(std::move(scene));
}
bool RenderWorker::Submit(std::uint64_t revision, const RenderView& source,
                          std::shared_ptr<const DecodedFrame> frame) {
  return impl_->Submit(revision, source, std::move(frame));
}
void RenderWorker::Close() {
  impl_->Close();
}
RenderSnapshot RenderWorker::snapshot() const {
  return impl_->snapshot();
}
}  // namespace rtc_client
