// Copyright (c) 2026 rtc-rk-win contributors.
/** @file native_video_sink.h
 *  @brief Nonblocking native-only M146 track outlet into bounded rendering.
 */
#ifndef RTC_RK_CLIENT_MEDIA_NATIVE_VIDEO_SINK_H_
#define RTC_RK_CLIENT_MEDIA_NATIVE_VIDEO_SINK_H_
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include "api/video/video_frame.h"
#include "api/video/video_sink_interface.h"
#include "rtc_client/video/render_worker.h"
namespace rtc_client::media {
struct NativeSinkSnapshot {
  std::uint64_t accepted = 0, rejected = 0, unsupported = 0;
  std::uint32_t width = 0, height = 0;
};
/** One immutable route per track attachment. Call RemoveSink and wait for its
 * SDK callback barrier before destruction. No CPU conversion/scaling/rotation
 * is requested. Rebind preserves the producer identity and updates scene
 * coordinates/revision atomically with respect to callbacks.
 */
class NativeVideoSink final
    : public webrtc::VideoSinkInterface<webrtc::VideoFrame> {
 public:
  NativeVideoSink(std::weak_ptr<RenderWorker> renderer, std::uint64_t revision,
                  RenderView view);
  void OnFrame(const webrtc::VideoFrame& frame) override;
  bool Rebind(std::uint64_t revision, RenderView view);
  NativeSinkSnapshot snapshot() const;

 private:
  const std::weak_ptr<RenderWorker> renderer_;
  std::mutex mutex_;
  std::uint64_t revision_;
  RenderView view_;
  std::atomic<std::uint64_t> accepted_{0}, rejected_{0}, unsupported_{0};
  std::atomic<std::uint64_t> dimensions_{0};
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_NATIVE_VIDEO_SINK_H_
