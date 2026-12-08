// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_viewport.h
 *  @brief Alpha aperture for an independently composited bottom video layer.
 */
#ifndef RTC_RK_CLIENT_UI_VIDEO_VIEWPORT_H_
#define RTC_RK_CLIENT_UI_VIDEO_VIEWPORT_H_
#include <QMouseEvent>
#include <QPaintEvent>
#include <QRect>
#include <QResizeEvent>
#include <QString>
#include <QWidget>
#include <cstdint>
#include <functional>
namespace rtc_client::ui {
enum class VideoPresentation { kPlaceholder, kPresenting, kUnavailable };
struct VideoViewportGeometry {
  QRect global_rect;
  QRect global_clip;
  bool visible = false;
};
/** Call before showing the top-level window. Non-video UI remains opaque. */
bool EnableVideoWindowAlpha(QWidget* window);
/** UI-thread-only. No decoder, frame or Wayland ownership is stored here.
 * A renderer must confirm actual frame presentation before kPresenting.
 * Stop/detach or loss must restore a non-presenting state first.
 */
class VideoViewport final : public QWidget {
 public:
  VideoViewport(QString name, QString uid, QWidget* parent);
  VideoViewport(const VideoViewport&) = delete;
  VideoViewport& operator=(const VideoViewport&) = delete;
  bool SetPresentation(std::uint64_t generation, VideoPresentation state);
  VideoViewportGeometry geometry_snapshot() const;
  void SetPeerName(QString name);
  QString peer_name() const { return name_; }
  void SetSelected(bool selected);
  void SetPlaceholderText(QString text);
  void SetActivationHandler(std::function<void(bool)> handler);
  bool has_activation_handler() const { return static_cast<bool>(activate_); }

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void resizeEvent(QResizeEvent* event) override;

 private:
  void PositionName();
  QString name_;
  QString placeholder_;
  std::function<void(bool)> activate_;
  bool selected_ = false;
  std::uint64_t generation_ = 0;
  VideoPresentation presentation_ = VideoPresentation::kPlaceholder;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_VIDEO_VIEWPORT_H_
