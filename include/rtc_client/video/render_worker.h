// Copyright (c) 2026 rtc-rk-win contributors.
/** @file render_worker.h
 *  @brief Bounded frame mailboxes and an exclusive display owner thread.
 */
#ifndef RTC_RK_CLIENT_VIDEO_RENDER_WORKER_H_
#define RTC_RK_CLIENT_VIDEO_RENDER_WORKER_H_
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "rtc_client/video/wayland_presenter.h"
namespace rtc_client {
struct RenderView {
  std::uint32_t id = 0;
  std::string mid, producer_id, uid;
  VideoRectangle rect;
};
struct RenderScene {
  std::uint64_t generation = 0, revision = 0;
  std::vector<RenderView> views;
};
struct RenderViewState {
  std::uint32_t id = 0;
  bool committed = false;
};
struct RenderSnapshot {
  std::uint64_t generation = 0, revision = 0, applied_revision = 0;
  std::array<RenderViewState, 4> views{};
  PresenterSnapshot presenter;
  std::uint64_t replaced = 0;
  bool closed = false;
};
/** Adapter operations and destruction occur exclusively on the render thread.
 * Pump and Close must honor the bounded WaylandPresenter timing contract.
 */
class RenderPort {
 public:
  virtual ~RenderPort() = default;
  // Called without Hide only for the same source with changed geometry. Keep
  // its existing buffer; a new source is always preceded by Hide.
  virtual PresentStatus SetView(const RenderView& view,
                                std::uint64_t generation) = 0;
  virtual PresentStatus Hide(std::uint32_t id) = 0;
  virtual PresentStatus Submit(std::uint32_t id,
                               std::shared_ptr<const DecodedFrame> frame) = 0;
  virtual PresentStatus Pump() = 0;
  virtual PresentStatus Close() = 0;
  virtual PresenterSnapshot snapshot() const = 0;
  virtual bool committed(std::uint32_t id) const = 0;
};
using RenderPortFactory =
    std::function<std::unique_ptr<RenderPort>(PresentStatus*)>;
/** Thread-safe controls; exclusive destruction joins actual port destruction.
 * Restore Qt placeholders BEFORE changing a scene or requesting close. Stop
 * sinks/decoder production BEFORE close. Each view retains at most one queued
 * frame; the presenter separately bounds compositor-owned buffers. A callback
 * must use the scene revision and producer identity captured when attached;
 * it must never relabel an old frame with the current revision.
 */
class RenderWorker final {
 public:
  static std::unique_ptr<RenderWorker> Create(std::uint64_t generation,
                                              RenderPortFactory factory);
  ~RenderWorker();
  RenderWorker(const RenderWorker&) = delete;
  RenderWorker& operator=(const RenderWorker&) = delete;
  bool SetScene(RenderScene scene);
  bool Submit(std::uint64_t revision, const RenderView& source,
              std::shared_ptr<const DecodedFrame> frame);
  void Close();
  RenderSnapshot snapshot() const;

 private:
  class Impl;
  explicit RenderWorker(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
// Production Wayland adapter. Factory invocation opens on the owner thread.
RenderPortFactory MakeWaylandRenderPort(WaylandCanvas canvas);
}  // namespace rtc_client
#endif  // RTC_RK_CLIENT_VIDEO_RENDER_WORKER_H_
