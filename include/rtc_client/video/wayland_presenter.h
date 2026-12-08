// Copyright (c) 2026 rtc-rk-win contributors.
/** @file wayland_presenter.h
 *  @brief Owner-thread bottom video layer with compositor-owned frame leases.
 */
#ifndef RTC_RK_CLIENT_VIDEO_WAYLAND_PRESENTER_H_
#define RTC_RK_CLIENT_VIDEO_WAYLAND_PRESENTER_H_
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include "rtc_client/video/frame.h"
namespace rtc_client {
enum class PresentStatus {
  kOk,
  kPending,
  kInvalid,
  kCapacity,
  kUnsupported,
  kConnection,
  kImport,
  kTimeout,
  kClosed
};
struct VideoRectangle {
  int x = 0, y = 0, width = 0, height = 0;
};
struct WaylandCanvas {
  int width = 1920, height = 1080;
  std::string socket;
};
struct PresenterSnapshot {
  PresentStatus status = PresentStatus::kOk;
  std::size_t inflight = 0, importing = 0;
  std::uint64_t submitted = 0, acknowledged = 0, released = 0;
  int native_error = 0;
};
struct VideoViewSnapshot {
  VideoRectangle rect;
  std::uint64_t generation = 0, epoch = 0;
  bool visible = false, committed = false;
};
/** All calls/destruction stay on one display thread, never Qt or decoder.
 * Caller restores Qt placeholder and stops decoder production before Close.
 * A successful Close proves committed buffers were released. Timeout is not
 * successful drain; destroy only after producer stop, and report the failure.
 * Single-output canvas; at most four fully visible rectangles, no partial crop.
 */
class WaylandPresenter final {
 public:
  static std::unique_ptr<WaylandPresenter> Open(WaylandCanvas canvas,
                                                PresentStatus* error);
  ~WaylandPresenter();
  WaylandPresenter(const WaylandPresenter&) = delete;
  WaylandPresenter& operator=(const WaylandPresenter&) = delete;
  PresentStatus SetView(std::uint32_t id, VideoRectangle rect,
                        std::uint64_t generation);
  PresentStatus Hide(std::uint32_t id);
  PresentStatus Submit(std::uint32_t id,
                       std::shared_ptr<const DecodedFrame> frame);
  PresentStatus Pump(int timeout_ms);
  PresentStatus Close();
  PresenterSnapshot snapshot() const;
  std::optional<VideoViewSnapshot> view_snapshot(std::uint32_t id) const;

 private:
  class Impl;
  explicit WaylandPresenter(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client
#endif  // RTC_RK_CLIENT_VIDEO_WAYLAND_PRESENTER_H_
