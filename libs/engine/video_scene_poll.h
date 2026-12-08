// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_scene_poll.h
 *  @brief Rate-limited metadata refresh until the current scene is ready.
 */
#ifndef RTC_RK_CLIENT_ENGINE_VIDEO_SCENE_POLL_H_
#define RTC_RK_CLIENT_ENGINE_VIDEO_SCENE_POLL_H_
#include <chrono>
#include <cstdint>
#include "rtc_client/media/video_receive.h"
namespace rtc_client::engine {
// Control-thread only. No SDK statistics, callbacks or per-frame allocations.
class VideoScenePoll final {
 public:
  using Time = std::chrono::steady_clock::time_point;
  void Accept(std::uint64_t revision, bool empty, Time now) {
    revision_ = empty ? 0 : revision;
    next_ = now;
    fast_until_ = now + std::chrono::seconds(3);
  }
  void Reset() { revision_ = 0; }
  bool due(Time now) const { return revision_ != 0 && now >= next_; }
  void Attempted(Time now) {
    // A missing keyframe must not disable refresh after the initial burst.
    // Queue rejection is throttled too, rather than retried every control tick.
    next_ = now + (now < fast_until_ ? std::chrono::milliseconds(40)
                                     : std::chrono::milliseconds(100));
  }
  void Observe(const media::VideoReceiveStatus& status) {
    if (media::ReadyVideoScene(status, revision_))
      Reset();
  }

 private:
  std::uint64_t revision_ = 0;
  Time next_{}, fast_until_{};
};
}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_VIDEO_SCENE_POLL_H_
