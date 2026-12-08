// Copyright (c) 2026 rtc-rk-win contributors.
/** @file wayland_render_port.cpp
 *  @brief Wayland ownership stays entirely inside the render worker.
 */
#include <array>
#include <utility>
#include "rtc_client/video/render_worker.h"
namespace rtc_client {
namespace {
class WaylandRenderPort final : public RenderPort {
 public:
  explicit WaylandRenderPort(std::unique_ptr<WaylandPresenter> presenter)
      : presenter_(std::move(presenter)) {}
  PresentStatus SetView(const RenderView& view,
                        std::uint64_t generation) override {
    if (view.id == 0 || view.id > views_.size() || generation == 0)
      return PresentStatus::kInvalid;
    auto& current = views_[view.id - 1];
    if (current.visible && current.frame_generation != 0) {
      const auto result =
          presenter_->SetView(view.id, view.rect, current.frame_generation);
      if (result != PresentStatus::kOk)
        return result;
      current.rect = view.rect;
      return PresentStatus::kOk;
    }
    current = {view.rect, 0, true};
    // Session generation and decoder/pool generation are different domains.
    // Delay surface creation until the first frame supplies its actual epoch.
    return PresentStatus::kOk;
  }
  PresentStatus Hide(std::uint32_t id) override {
    if (id == 0 || id > views_.size())
      return PresentStatus::kInvalid;
    auto& view = views_[id - 1];
    const auto result =
        view.frame_generation == 0 ? PresentStatus::kOk : presenter_->Hide(id);
    view = {};
    return result;
  }
  PresentStatus Submit(std::uint32_t id,
                       std::shared_ptr<const DecodedFrame> frame) override {
    if (id == 0 || id > views_.size() || !frame || !views_[id - 1].visible ||
        frame->description().generation == 0)
      return PresentStatus::kInvalid;
    auto& view = views_[id - 1];
    const auto generation = frame->description().generation;
    const auto configured = presenter_->SetView(id, view.rect, generation);
    if (configured != PresentStatus::kOk)
      return configured;
    view.frame_generation = generation;
    return presenter_->Submit(id, std::move(frame));
  }
  PresentStatus Pump() override { return presenter_->Pump(0); }
  PresentStatus Close() override { return presenter_->Close(); }
  PresenterSnapshot snapshot() const override { return presenter_->snapshot(); }
  bool committed(std::uint32_t id) const override {
    const auto view = presenter_->view_snapshot(id);
    return id > 0 && id <= views_.size() && views_[id - 1].visible && view &&
           view->generation == views_[id - 1].frame_generation &&
           view->visible && view->committed;
  }

 private:
  struct View {
    VideoRectangle rect;
    std::uint64_t frame_generation = 0;
    bool visible = false;
  };
  std::array<View, 4> views_{};
  std::unique_ptr<WaylandPresenter> presenter_;
};
}  // namespace
RenderPortFactory MakeWaylandRenderPort(WaylandCanvas canvas) {
  return [canvas = std::move(canvas)](
             PresentStatus* error) -> std::unique_ptr<RenderPort> {
    auto presenter = WaylandPresenter::Open(canvas, error);
    if (!presenter)
      return nullptr;
    return std::make_unique<WaylandRenderPort>(std::move(presenter));
  };
}
}  // namespace rtc_client
