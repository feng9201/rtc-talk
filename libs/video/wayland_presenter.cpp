// Copyright (c) 2026 rtc-rk-win contributors.
/** @file wayland_presenter.cpp
 *  @brief Wayland protocol owner; NV12 imports retain frames until release.
 */
#include "rtc_client/video/wayland_presenter.h"
#include <drm/drm_fourcc.h>
#include <poll.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <exception>
#include <limits>
#include <map>
#include <memory>
#include <thread>
#include <utility>
#include "linux-dmabuf-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "xdg-shell-client-protocol.h"
namespace rtc_client {
namespace {
using Clock = std::chrono::steady_clock;
}
class WaylandPresenter::Impl final {
 public:
  explicit Impl(WaylandCanvas canvas)
      : canvas_(std::move(canvas)), owner_(std::this_thread::get_id()) {}
  struct View {
    wl_surface* surface = nullptr;
    wl_subsurface* sub = nullptr;
    wp_viewport* viewport = nullptr;
    std::uint64_t generation = 0, epoch = 0;
    bool visible = false, committed = false, attached = false;
    VideoRectangle rect;
  };
  struct Import {
    Impl* owner;
    std::uint32_t view;
    std::uint64_t epoch;
    std::shared_ptr<const DecodedFrame> frame;
  };
  struct Acknowledgement {
    Impl* owner;
    std::uint32_t view;
    std::uint64_t epoch;
  };
  ~Impl() {
    // Producer must already have stopped. Disconnect before dropping any
    // remaining leases on abnormal shutdown; never reuse the old decoder pool.
    if (display_) {
      for (auto& item : acks_) {
        wl_callback_destroy(item.first);
      }
      for (auto& item : imports_) {
        zwp_linux_buffer_params_v1_destroy(item.first);
      }
      for (auto& item : frames_) {
        wl_buffer_destroy(item.first);
      }
      for (auto& item : views_) {
        if (item.second.viewport)
          wp_viewport_destroy(item.second.viewport);
        if (item.second.sub)
          wl_subsurface_destroy(item.second.sub);
        if (item.second.surface)
          wl_surface_destroy(item.second.surface);
      }
      if (root_buffer_)
        wl_buffer_destroy(root_buffer_);
      if (root_viewport_)
        wp_viewport_destroy(root_viewport_);
      if (toplevel_)
        xdg_toplevel_destroy(toplevel_);
      if (xdg_surface_)
        xdg_surface_destroy(xdg_surface_);
      if (root_)
        wl_surface_destroy(root_);
      if (wm_)
        xdg_wm_base_destroy(wm_);
      if (dmabuf_)
        zwp_linux_dmabuf_v1_destroy(dmabuf_);
      if (viewporter_)
        wp_viewporter_destroy(viewporter_);
      if (subcompositor_)
        wl_subcompositor_destroy(subcompositor_);
      if (shm_)
        wl_shm_destroy(shm_);
      if (compositor_)
        wl_compositor_destroy(compositor_);
      if (registry_)
        wl_registry_destroy(registry_);
      wl_display_disconnect(display_);
    }
    imports_.clear();
    frames_.clear();
  }
  bool OnOwner() const { return owner_ == std::this_thread::get_id(); }
  void Fail(PresentStatus status) {
    state_.status = status;
    state_.native_error = display_ ? wl_display_get_error(display_) : errno;
  }
  static void Global(void* data, wl_registry* registry, std::uint32_t name,
                     const char* interface, std::uint32_t version) noexcept {
    auto& self = *static_cast<Impl*>(data);
    if (!std::strcmp(interface, "wl_compositor") && version >= 4)
      self.compositor_ = static_cast<wl_compositor*>(
          wl_registry_bind(registry, name, &wl_compositor_interface, 4));
    else if (!std::strcmp(interface, "wl_shm"))
      self.shm_ = static_cast<wl_shm*>(
          wl_registry_bind(registry, name, &wl_shm_interface, 1));
    else if (!std::strcmp(interface, "wl_subcompositor"))
      self.subcompositor_ = static_cast<wl_subcompositor*>(
          wl_registry_bind(registry, name, &wl_subcompositor_interface, 1));
    else if (!std::strcmp(interface, "wp_viewporter"))
      self.viewporter_ = static_cast<wp_viewporter*>(
          wl_registry_bind(registry, name, &wp_viewporter_interface, 1));
    else if (!std::strcmp(interface, "zwp_linux_dmabuf_v1") && version >= 3) {
      self.dmabuf_ = static_cast<zwp_linux_dmabuf_v1*>(
          wl_registry_bind(registry, name, &zwp_linux_dmabuf_v1_interface, 3));
      static const zwp_linux_dmabuf_v1_listener listener{Format, Modifier};
      zwp_linux_dmabuf_v1_add_listener(self.dmabuf_, &listener, &self);
    } else if (!std::strcmp(interface, "xdg_wm_base")) {
      self.wm_ = static_cast<xdg_wm_base*>(
          wl_registry_bind(registry, name, &xdg_wm_base_interface,
                           std::min<std::uint32_t>(version, 4)));
      static const xdg_wm_base_listener listener{Ping};
      xdg_wm_base_add_listener(self.wm_, &listener, &self);
    }
  }
  static void Removed(void*, wl_registry*, std::uint32_t) noexcept {}
  static void ShmFormat(void*, wl_shm*, std::uint32_t) noexcept {}
  static void Format(void* data, zwp_linux_dmabuf_v1*,
                     std::uint32_t format) noexcept {
    if (format == DRM_FORMAT_NV12)
      static_cast<Impl*>(data)->nv12_ = true;
  }
  static void Modifier(void* data, zwp_linux_dmabuf_v1*, std::uint32_t format,
                       std::uint32_t high, std::uint32_t low) noexcept {
    auto& self = *static_cast<Impl*>(data);
    const auto modifier = (static_cast<std::uint64_t>(high) << 32) | low;
    if (format != DRM_FORMAT_NV12) {
      return;
    }
    if (modifier == DRM_FORMAT_MOD_LINEAR) {
      self.nv12_ = true;
      self.wire_modifier_ = DRM_FORMAT_MOD_LINEAR;
    } else if (modifier == DRM_FORMAT_MOD_INVALID) {
      // Advertised implicit layout. Do not invent explicit LINEAR support.
      self.nv12_ = true;
    }
  }
  static void Ping(void*, xdg_wm_base* base, std::uint32_t serial) noexcept {
    xdg_wm_base_pong(base, serial);
  }
  static void Configured(void* data, xdg_surface* surface,
                         std::uint32_t serial) noexcept {
    xdg_surface_ack_configure(surface, serial);
    static_cast<Impl*>(data)->configured_ = true;
  }
  static void TopConfigured(void* data, xdg_toplevel*, std::int32_t width,
                            std::int32_t height, wl_array*) noexcept {
    auto& self = *static_cast<Impl*>(data);
    if (width > 0 && height > 0) {
      self.canvas_.width = width;
      self.canvas_.height = height;
    }
  }
  static void TopClosed(void* data, xdg_toplevel*) noexcept {
    static_cast<Impl*>(data)->Fail(PresentStatus::kClosed);
  }
  static void Bounds(void*, xdg_toplevel*, std::int32_t,
                     std::int32_t) noexcept {}
  static void Capabilities(void*, xdg_toplevel*, wl_array*) noexcept {}
  static void SyncDone(void* data, wl_callback*, std::uint32_t) noexcept {
    *static_cast<bool*>(data) = true;
  }
  bool Synchronize() {
    bool done = false;
    auto* callback = wl_display_sync(display_);
    if (!callback)
      return false;
    static const wl_callback_listener listener{SyncDone};
    wl_callback_add_listener(callback, &listener, &done);
    const auto deadline = Clock::now() + std::chrono::milliseconds(500);
    while (!done && Clock::now() < deadline &&
           state_.status == PresentStatus::kOk) {
      Pump(10);
    }
    wl_callback_destroy(callback);
    return done;
  }
  bool Initialize() {
    display_ = wl_display_connect(
        canvas_.socket.empty() ? nullptr : canvas_.socket.c_str());
    if (!display_) {
      Fail(PresentStatus::kConnection);
      return false;
    }
    registry_ = wl_display_get_registry(display_);
    static const wl_registry_listener listener{Global, Removed};
    wl_registry_add_listener(registry_, &listener, this);
    if (!Synchronize()) {
      Fail(PresentStatus::kTimeout);
      return false;
    }
    if (shm_) {
      static const wl_shm_listener shm_listener{ShmFormat};
      wl_shm_add_listener(shm_, &shm_listener, this);
    }
    if (!Synchronize()) {
      Fail(PresentStatus::kTimeout);
      return false;
    }
    if (!compositor_ || !shm_ || !subcompositor_ || !wm_ || !dmabuf_ ||
        !viewporter_ || !nv12_) {
      Fail(PresentStatus::kUnsupported);
      return false;
    }
    root_ = wl_compositor_create_surface(compositor_);
    root_viewport_ = wp_viewporter_get_viewport(viewporter_, root_);
    xdg_surface_ = xdg_wm_base_get_xdg_surface(wm_, root_);
    toplevel_ = xdg_surface_get_toplevel(xdg_surface_);
    static const xdg_surface_listener surface_listener{Configured};
    xdg_surface_add_listener(xdg_surface_, &surface_listener, this);
    static const xdg_toplevel_listener top_listener{TopConfigured, TopClosed,
                                                    Bounds, Capabilities};
    xdg_toplevel_add_listener(toplevel_, &top_listener, this);
    xdg_toplevel_set_app_id(toplevel_, "rtc-talk-rk.video");
    // Same BSP Weston convention as sbdc; not a portable XDG stacking promise.
    xdg_toplevel_set_title(toplevel_, "flags=-stay-on-top|stay-on-bottom");
    xdg_toplevel_set_fullscreen(toplevel_, nullptr);
    auto* input = wl_compositor_create_region(compositor_);
    wl_surface_set_input_region(root_, input);
    wl_region_destroy(input);
    wl_surface_commit(root_);
    const auto deadline = Clock::now() + std::chrono::milliseconds(500);
    while (!configured_ && Clock::now() < deadline &&
           state_.status == PresentStatus::kOk)
      Pump(10);
    if (!configured_) {
      Fail(PresentStatus::kTimeout);
      return false;
    }
    // Immutable single-pixel backing. Video uses DMA-BUF, not mutable SHM.
    const int fd = memfd_create("rtc-video-background", MFD_CLOEXEC);
    if (fd < 0) {
      Fail(PresentStatus::kConnection);
      return false;
    }
    if (ftruncate(fd, 4) != 0) {
      close(fd);
      Fail(PresentStatus::kConnection);
      return false;
    }
    void* pixels = mmap(nullptr, 4, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (pixels == MAP_FAILED) {
      close(fd);
      Fail(PresentStatus::kConnection);
      return false;
    }
    *static_cast<std::uint32_t*>(pixels) = 0xff0b0d10;
    auto* pool = wl_shm_create_pool(shm_, fd, 4);
    root_buffer_ =
        wl_shm_pool_create_buffer(pool, 0, 1, 1, 4, WL_SHM_FORMAT_XRGB8888);
    wl_shm_pool_destroy(pool);
    munmap(pixels, 4);
    close(fd);
    wp_viewport_set_destination(root_viewport_, canvas_.width, canvas_.height);
    wl_surface_attach(root_, root_buffer_, 0, 0);
    wl_surface_damage_buffer(root_, 0, 0, 1, 1);
    wl_surface_commit(root_);
    return Synchronize();
  }
  PresentStatus Pump(int timeout) {
    if (!OnOwner() || timeout < 0 || timeout > 50)
      return PresentStatus::kInvalid;
    if (!display_ || state_.status != PresentStatus::kOk)
      return state_.status;
    while (wl_display_prepare_read(display_) != 0) {
      if (wl_display_dispatch_pending(display_) < 0) {
        Fail(PresentStatus::kConnection);
        return state_.status;
      }
    }
    const int flushed = wl_display_flush(display_);
    if (flushed < 0 && errno != EAGAIN) {
      wl_display_cancel_read(display_);
      Fail(PresentStatus::kConnection);
      return state_.status;
    }
    pollfd descriptor{wl_display_get_fd(display_),
                      static_cast<short>(POLLIN | (flushed < 0 ? POLLOUT : 0)),
                      0};
    const int result = poll(&descriptor, 1, timeout);
    if (result < 0 && errno == EINTR) {
      wl_display_cancel_read(display_);
      return state_.status;
    }
    if (result < 0 || descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) {
      wl_display_cancel_read(display_);
      Fail(PresentStatus::kConnection);
      return state_.status;
    }
    if (descriptor.revents & POLLIN) {
      if (wl_display_read_events(display_) < 0) {
        Fail(PresentStatus::kConnection);
        return state_.status;
      }
    } else
      wl_display_cancel_read(display_);
    if (wl_display_dispatch_pending(display_) < 0)
      Fail(PresentStatus::kConnection);
    return state_.status;
  }
  PresentStatus SetView(std::uint32_t id, VideoRectangle rect,
                        std::uint64_t generation) {
    if (!OnOwner() || closing_ || id == 0 || id > 4 || generation == 0 ||
        rect.x < 0 || rect.y < 0 || rect.width <= 0 || rect.height <= 0 ||
        static_cast<std::int64_t>(rect.x) + rect.width > canvas_.width ||
        static_cast<std::int64_t>(rect.y) + rect.height > canvas_.height)
      return PresentStatus::kInvalid;
    if (state_.status != PresentStatus::kOk) {
      return state_.status;
    }
    auto& view = views_[id];
    if (generation < view.generation)
      return PresentStatus::kInvalid;
    if (!view.surface) {
      view.surface = wl_compositor_create_surface(compositor_);
      view.sub =
          wl_subcompositor_get_subsurface(subcompositor_, view.surface, root_);
      wl_subsurface_set_desync(view.sub);
      view.viewport = wp_viewporter_get_viewport(viewporter_, view.surface);
      auto* empty = wl_compositor_create_region(compositor_);
      wl_surface_set_input_region(view.surface, empty);
      wl_region_destroy(empty);
    }
    if (view.visible && view.generation == generation &&
        view.rect.x == rect.x && view.rect.y == rect.y &&
        view.rect.width == rect.width && view.rect.height == rect.height) {
      return PresentStatus::kOk;
    }
    // A geometry-only update can reuse the compositor-owned buffer. A new
    // decoder epoch still requires a fresh import before becoming ready.
    const bool retain_buffer =
        view.visible && view.attached && view.generation == generation;
    view.committed = false;
    view.attached = retain_buffer;
    view.generation = generation;
    ++view.epoch;
    view.rect = rect;
    view.visible = true;
    wl_subsurface_set_position(view.sub, rect.x, rect.y);
    wp_viewport_set_destination(view.viewport, rect.width, rect.height);
    wl_surface_commit(view.surface);
    wl_surface_commit(root_);
    if (retain_buffer)
      QueueAcknowledgement(id, view.epoch);
    return state_.status;
  }
  PresentStatus Hide(std::uint32_t id) {
    if (!OnOwner())
      return PresentStatus::kInvalid;
    const auto found = views_.find(id);
    if (found == views_.end())
      return PresentStatus::kInvalid;
    auto& view = found->second;
    view.visible = false;
    view.attached = false;
    view.committed = false;
    ++view.epoch;
    // The retired slot no longer owns a decoder generation. Another source
    // may have an older independent generation; epoch guards stale callbacks.
    view.generation = 0;
    // Hide retires the subsurface, not the buffer lease. Merely attaching
    // NULL can leave the BSP compositor's last scanout reference alive while
    // an opaque Qt window covers the plane. Destroying the surface removes
    // that reference; frames_ still owns DMA-BUFs until wl_buffer.release.
    if (view.surface) {
      wl_surface_attach(view.surface, nullptr, 0, 0);
      wl_surface_commit(view.surface);
      if (view.viewport) {
        wp_viewport_destroy(view.viewport);
        view.viewport = nullptr;
      }
      if (view.sub) {
        wl_subsurface_destroy(view.sub);
        view.sub = nullptr;
      }
      wl_surface_destroy(view.surface);
      view.surface = nullptr;
    }
    wl_surface_damage_buffer(root_, 0, 0, 1, 1);
    wl_surface_commit(root_);
    return state_.status;
  }
  static void Released(void* data, wl_buffer* buffer) noexcept {
    auto& self = *static_cast<Impl*>(data);
    const auto found = self.frames_.find(buffer);
    if (found != self.frames_.end()) {
      self.frames_.erase(found);
      ++self.state_.released;
    }
    wl_buffer_destroy(buffer);
  }
  static void Acknowledged(void* data, wl_callback* callback,
                           std::uint32_t) noexcept {
    auto& ack = *static_cast<Acknowledgement*>(data);
    auto& self = *ack.owner;
    const auto view = self.views_.find(ack.view);
    if (view != self.views_.end() && view->second.visible &&
        view->second.epoch == ack.epoch) {
      view->second.committed = true;
      ++self.state_.acknowledged;
    }
    wl_callback_destroy(callback);
    self.acks_.erase(callback);
  }
  void QueueAcknowledgement(std::uint32_t id, std::uint64_t epoch) {
    if (acks_.size() >= 8) {
      Fail(PresentStatus::kCapacity);
      return;
    }
    auto ack =
        std::make_unique<Acknowledgement>(Acknowledgement{this, id, epoch});
    auto* sync = wl_display_sync(display_);
    if (!sync) {
      Fail(PresentStatus::kImport);
      return;
    }
    try {
      acks_.emplace(sync, std::move(ack));
    } catch (...) {
      wl_callback_destroy(sync);
      throw;
    }
    static const wl_callback_listener listener{Acknowledged};
    wl_callback_add_listener(sync, &listener, acks_.at(sync).get());
  }
  static void Created(void* data, zwp_linux_buffer_params_v1* params,
                      wl_buffer* buffer) noexcept {
    auto& import = *static_cast<Import*>(data);
    auto& self = *import.owner;
    try {
      const auto found = self.views_.find(import.view);
      if (found == self.views_.end() || !found->second.visible ||
          found->second.epoch != import.epoch || self.closing_) {
        wl_buffer_destroy(buffer);
      } else {
        auto& view = found->second;
        self.frames_.emplace(buffer, import.frame);
        static const wl_buffer_listener listener{Released};
        wl_buffer_add_listener(buffer, &listener, &self);
        wl_surface_attach(view.surface, buffer, 0, 0);
        view.attached = true;
        const auto& d = import.frame->description();
        wl_surface_damage_buffer(view.surface, 0, 0, static_cast<int>(d.width),
                                 static_cast<int>(d.height));
        wl_surface_commit(view.surface);
        wl_surface_commit(self.root_);
        ++self.state_.submitted;
        self.QueueAcknowledgement(import.view, import.epoch);
      }
    } catch (...) {
      if (self.frames_.find(buffer) == self.frames_.end()) {
        wl_buffer_destroy(buffer);
      }
      self.Fail(PresentStatus::kImport);
    }
    zwp_linux_buffer_params_v1_destroy(params);
    self.imports_.erase(params);
  }
  static void ImportFailed(void* data,
                           zwp_linux_buffer_params_v1* params) noexcept {
    auto& self = *static_cast<Import*>(data)->owner;
    self.Fail(PresentStatus::kImport);
    zwp_linux_buffer_params_v1_destroy(params);
    self.imports_.erase(params);
  }
  PresentStatus Submit(std::uint32_t id,
                       std::shared_ptr<const DecodedFrame> frame) {
    if (!OnOwner() || !frame || closing_)
      return PresentStatus::kInvalid;
    if (state_.status != PresentStatus::kOk)
      return state_.status;
    const auto found = views_.find(id);
    if (found == views_.end() || !found->second.visible ||
        found->second.generation != frame->description().generation)
      return PresentStatus::kInvalid;
    if (!imports_.empty() || frames_.size() >= 8 || acks_.size() >= 8)
      return PresentStatus::kCapacity;
    const auto& d = frame->description();
    if (!ValidFrameDescription(d) || d.y_offset > UINT32_MAX ||
        d.uv_offset > UINT32_MAX || d.modifier != 0 || d.rotation != 0)
      return PresentStatus::kInvalid;
    auto import = std::make_unique<Import>(
        Import{this, id, found->second.epoch, std::move(frame)});
    auto* params = zwp_linux_dmabuf_v1_create_params(dmabuf_);
    static const zwp_linux_buffer_params_v1_listener listener{Created,
                                                              ImportFailed};
    wl_proxy* proxy = reinterpret_cast<wl_proxy*>(params);
    if (!proxy)
      return PresentStatus::kImport;
    imports_.emplace(params, std::move(import));
    zwp_linux_buffer_params_v1_add_listener(params, &listener,
                                            imports_.at(params).get());
    zwp_linux_buffer_params_v1_add(
        params, d.fd, 0, static_cast<std::uint32_t>(d.y_offset), d.y_stride,
        static_cast<std::uint32_t>(wire_modifier_ >> 32),
        static_cast<std::uint32_t>(wire_modifier_));
    zwp_linux_buffer_params_v1_add(
        params, d.fd, 1, static_cast<std::uint32_t>(d.uv_offset), d.uv_stride,
        static_cast<std::uint32_t>(wire_modifier_ >> 32),
        static_cast<std::uint32_t>(wire_modifier_));
    zwp_linux_buffer_params_v1_create(params, static_cast<int>(d.width),
                                      static_cast<int>(d.height),
                                      DRM_FORMAT_NV12, 0);
    return PresentStatus::kPending;
  }
  PresentStatus Close() {
    if (!OnOwner())
      return PresentStatus::kInvalid;
    if (closed_)
      return PresentStatus::kClosed;
    closing_ = true;
    for (const auto& item : views_)
      Hide(item.first);
    const auto deadline = Clock::now() + std::chrono::milliseconds(500);
    while ((!frames_.empty() || !imports_.empty() || !acks_.empty()) &&
           Clock::now() < deadline && state_.status == PresentStatus::kOk)
      Pump(10);
    if (state_.status != PresentStatus::kOk)
      return state_.status;
    if (!frames_.empty() || !imports_.empty() || !acks_.empty())
      return PresentStatus::kTimeout;
    if (!Synchronize())
      return PresentStatus::kTimeout;
    closed_ = true;
    return PresentStatus::kOk;
  }
  PresenterSnapshot Snapshot() const {
    if (!OnOwner()) {
      PresenterSnapshot invalid;
      invalid.status = PresentStatus::kInvalid;
      return invalid;
    }
    auto value = state_;
    value.inflight = frames_.size();
    value.importing = imports_.size();
    return value;
  }
  std::optional<VideoViewSnapshot> ViewSnapshot(std::uint32_t id) const {
    if (!OnOwner()) {
      return std::nullopt;
    }
    const auto view = views_.find(id);
    if (view == views_.end()) {
      return std::nullopt;
    }
    const auto& value = view->second;
    return VideoViewSnapshot{value.rect, value.generation, value.epoch,
                             value.visible,
                             value.visible && value.committed &&
                                 state_.status == PresentStatus::kOk};
  }
  WaylandCanvas canvas_;
  const std::thread::id owner_;
  PresenterSnapshot state_;
  bool configured_ = false, nv12_ = false, closing_ = false, closed_ = false;
  std::uint64_t wire_modifier_ = DRM_FORMAT_MOD_INVALID;
  wl_display* display_ = nullptr;
  wl_registry* registry_ = nullptr;
  wl_compositor* compositor_ = nullptr;
  wl_shm* shm_ = nullptr;
  wl_subcompositor* subcompositor_ = nullptr;
  wp_viewporter* viewporter_ = nullptr;
  zwp_linux_dmabuf_v1* dmabuf_ = nullptr;
  xdg_wm_base* wm_ = nullptr;
  wl_surface* root_ = nullptr;
  xdg_surface* xdg_surface_ = nullptr;
  xdg_toplevel* toplevel_ = nullptr;
  wp_viewport* root_viewport_ = nullptr;
  wl_buffer* root_buffer_ = nullptr;
  std::map<std::uint32_t, View> views_;
  std::map<wl_buffer*, std::shared_ptr<const DecodedFrame>> frames_;
  std::map<zwp_linux_buffer_params_v1*, std::unique_ptr<Import>> imports_;
  std::map<wl_callback*, std::unique_ptr<Acknowledgement>> acks_;
};
WaylandPresenter::WaylandPresenter(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
WaylandPresenter::~WaylandPresenter() = default;
std::unique_ptr<WaylandPresenter> WaylandPresenter::Open(WaylandCanvas canvas,
                                                         PresentStatus* error) {
  if (!error)
    return {};
  *error = PresentStatus::kInvalid;
  if (canvas.width <= 0 || canvas.height <= 0 || canvas.width > 8192 ||
      canvas.height > 8192 || canvas.socket.size() > 4096 ||
      canvas.socket.find('\0') != std::string::npos)
    return {};
  auto impl = std::make_unique<Impl>(std::move(canvas));
  if (!impl->Initialize()) {
    *error = impl->state_.status == PresentStatus::kOk
                 ? PresentStatus::kConnection
                 : impl->state_.status;
    return {};
  }
  *error = PresentStatus::kOk;
  return std::unique_ptr<WaylandPresenter>(
      new WaylandPresenter(std::move(impl)));
}
PresentStatus WaylandPresenter::SetView(std::uint32_t id, VideoRectangle rect,
                                        std::uint64_t generation) {
  return impl_->SetView(id, rect, generation);
}
PresentStatus WaylandPresenter::Hide(std::uint32_t id) {
  return impl_->Hide(id);
}
PresentStatus WaylandPresenter::Submit(
    std::uint32_t id, std::shared_ptr<const DecodedFrame> frame) {
  return impl_->Submit(id, std::move(frame));
}
PresentStatus WaylandPresenter::Pump(int timeout_ms) {
  return impl_->Pump(timeout_ms);
}
PresentStatus WaylandPresenter::Close() {
  return impl_->Close();
}
PresenterSnapshot WaylandPresenter::snapshot() const {
  return impl_->Snapshot();
}
std::optional<VideoViewSnapshot> WaylandPresenter::view_snapshot(
    std::uint32_t id) const {
  return impl_->ViewSnapshot(id);
}
}  // namespace rtc_client
