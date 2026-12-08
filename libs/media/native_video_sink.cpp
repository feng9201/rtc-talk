// Copyright (c) 2026 rtc-rk-win contributors.
/** @file native_video_sink.cpp
 *  @brief SDK callback retains only the MPP lease, never a Wayland object.
 */
#include "native_video_sink.h"
#include <utility>
#include "mpp_video_decoder.h"
namespace rtc_client::media {
NativeVideoSink::NativeVideoSink(std::weak_ptr<RenderWorker> renderer,
                                 std::uint64_t revision, RenderView view)
    : renderer_(std::move(renderer)),
      revision_(revision),
      view_(std::move(view)) {}
bool NativeVideoSink::Rebind(std::uint64_t revision, RenderView view) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (view.mid != view_.mid || view.uid != view_.uid ||
      view.producer_id != view_.producer_id) {
    return false;
  }
  revision_ = revision;
  view_ = std::move(view);
  return true;
}
void NativeVideoSink::OnFrame(const webrtc::VideoFrame& frame) {
  try {
    if (frame.rotation() != webrtc::kVideoRotation_0) {
      unsupported_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    auto native = MppFrameFromBuffer(frame.video_frame_buffer().get());
    if (!native) {
      unsupported_.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    auto renderer = renderer_.lock();
    const auto width = native->description().width;
    const auto height = native->description().height;
    std::lock_guard<std::mutex> lock(mutex_);
    if (renderer && renderer->Submit(revision_, view_, std::move(native))) {
      dimensions_.store((static_cast<std::uint64_t>(width) << 32) | height,
                        std::memory_order_relaxed);
      accepted_.fetch_add(1, std::memory_order_relaxed);
    } else {
      rejected_.fetch_add(1, std::memory_order_relaxed);
    }
  } catch (...) {
    // SDK callbacks never propagate allocation/control-boundary exceptions.
    rejected_.fetch_add(1, std::memory_order_relaxed);
  }
}
NativeSinkSnapshot NativeVideoSink::snapshot() const {
  const auto dimensions = dimensions_.load(std::memory_order_relaxed);
  return {accepted_.load(std::memory_order_relaxed),
          rejected_.load(std::memory_order_relaxed),
          unsupported_.load(std::memory_order_relaxed),
          static_cast<std::uint32_t>(dimensions >> 32),
          static_cast<std::uint32_t>(dimensions)};
}
}  // namespace rtc_client::media
