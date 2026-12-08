// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_viewport.cpp
 *  @brief Clear the backing-store aperture, retaining opaque GUI surroundings.
 */
#include "video_viewport.h"
#include <QFontMetrics>
#include <QLabel>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QResizeEvent>
#include <QThread>
#include <QVBoxLayout>
#include <QVariant>
#include <utility>
#include "desktop/theme.h"
namespace rtc_client::ui {
bool EnableVideoWindowAlpha(QWidget* window) {
  if (!window || window->isVisible() || window->window() != window ||
      QThread::currentThread() != window->thread()) {
    return false;
  }
  window->setAttribute(Qt::WA_TranslucentBackground, true);
  window->setAttribute(Qt::WA_OpaquePaintEvent, false);
  window->setAttribute(Qt::WA_StyledBackground, true);
  return true;
}
VideoViewport::VideoViewport(QString name, QString uid, QWidget* parent)
    : QWidget(parent), name_(std::move(name)) {
  setObjectName("video-viewport");
  setCursor(Qt::PointingHandCursor);
  setProperty("peer-uid", uid);
  setProperty("video-source", 1);
  setMinimumSize(150, 160);
  setAutoFillBackground(false);
  setAttribute(Qt::WA_StyledBackground, false);
  setAttribute(Qt::WA_OpaquePaintEvent, false);
  auto* label = new QLabel(this);
  label->setObjectName("video-peer-name");
  label->setAttribute(Qt::WA_TransparentForMouseEvents, true);
  label->setTextFormat(Qt::PlainText);
  label->setStyleSheet(
      "background:rgba(9,17,26,210);color:#c6dded;border-radius:5px;"
      "padding:4px 8px;font-size:12px;");
  PositionName();
}
void VideoViewport::PositionName() {
  auto* label = findChild<QLabel*>("video-peer-name");
  if (!label)
    return;
  const int available = qMin(360, qMax(0, width() - 24));
  label->setVisible(available >= 24);
  label->setMaximumWidth(available);
  label->setText(
      QFontMetrics(label->font())
          .elidedText(name_, Qt::ElideRight, qMax(0, available - 16)));
  label->setToolTip(name_);
  label->adjustSize();
  label->move(12, 12);
  label->raise();
}
void VideoViewport::resizeEvent(QResizeEvent* event) {
  QWidget::resizeEvent(event);
  PositionName();
}
void VideoViewport::SetPeerName(QString name) {
  if (name == name_)
    return;
  name_ = std::move(name);
  PositionName();
  update();
}
void VideoViewport::SetPlaceholderText(QString text) {
  if (placeholder_ == text)
    return;
  placeholder_ = std::move(text);
  update();
}
void VideoViewport::SetSelected(bool selected) {
  if (selected_ == selected)
    return;
  selected_ = selected;
  update();
}
void VideoViewport::SetActivationHandler(std::function<void(bool)> handler) {
  activate_ = std::move(handler);
}
void VideoViewport::mousePressEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && activate_) {
    activate_(false);
    event->accept();
    return;
  }
  QWidget::mousePressEvent(event);
}
void VideoViewport::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && activate_) {
    activate_(true);
    event->accept();
    return;
  }
  QWidget::mouseDoubleClickEvent(event);
}
bool VideoViewport::SetPresentation(std::uint64_t generation,
                                    VideoPresentation state) {
  if (QThread::currentThread() != thread() || generation == 0 ||
      generation < generation_) {
    return false;
  }
  if (state != VideoPresentation::kPlaceholder &&
      state != VideoPresentation::kPresenting &&
      state != VideoPresentation::kUnavailable) {
    return false;
  }
  if (state == VideoPresentation::kPresenting &&
      !window()->testAttribute(Qt::WA_TranslucentBackground)) {
    return false;
  }
  if (generation_ == generation && presentation_ == state)
    return true;
  generation_ = generation;
  presentation_ = state;
  update();
  return true;
}
VideoViewportGeometry VideoViewport::geometry_snapshot() const {
  VideoViewportGeometry value;
  if (QThread::currentThread() != thread()) {
    return value;
  }
  value.global_rect = QRect(mapToGlobal(QPoint(0, 0)), size());
  value.global_clip = value.global_rect;
  for (auto* ancestor = parentWidget(); ancestor;
       ancestor = ancestor->parentWidget()) {
    value.global_clip = value.global_clip.intersected(
        QRect(ancestor->mapToGlobal(QPoint(0, 0)), ancestor->size()));
  }
  value.visible = isVisible() && !isMinimized() && !window()->isMinimized() &&
                  !value.global_clip.isEmpty();
  if (!value.visible) {
    value.global_clip = {};
  }
  return value;
}
void VideoViewport::paintEvent(QPaintEvent*) {
  QPainter painter(this);
  painter.setRenderHint(QPainter::Antialiasing);
  QPainterPath aperture;
  aperture.addRoundedRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5), 12, 12);
  if (presentation_ == VideoPresentation::kPresenting) {
    // The parent/style background may already occupy the backing store. A
    // transparent brush with SourceOver cannot erase it; Source must clear it.
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.fillPath(aperture, Qt::transparent);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
  } else {
    QLinearGradient gradient(rect().topLeft(), rect().bottomRight());
    gradient.setColorAt(0, QColor("#18252f"));
    gradient.setColorAt(1, QColor("#0a1015"));
    painter.fillPath(aperture, gradient);
    const int diameter = qBound(48, qMin(width(), height()) / 3, 88);
    const QRect avatar((width() - diameter) / 2, (height() - diameter) / 2 - 16,
                       diameter, diameter);
    painter.setBrush(QColor("#223746"));
    painter.setPen(QColor("#37586b"));
    painter.drawEllipse(avatar);
    auto font = painter.font();
    font.setPixelSize(qMax(18, diameter / 3));
    font.setBold(true);
    painter.setFont(font);
    painter.setPen(QColor("#c6dded"));
    painter.drawText(avatar, Qt::AlignCenter,
                     presentation_ == VideoPresentation::kUnavailable
                         ? QStringLiteral("!")
                         : theme::AvatarText(name_));
    font.setBold(false);
    font.setPixelSize(12);
    painter.setFont(font);
    painter.setPen(QColor("#8ea4b7"));
    painter.drawText(QRect(12, avatar.bottom() + 10, qMax(0, width() - 24), 22),
                     Qt::AlignCenter, placeholder_);
  }
  painter.setPen(
      QPen(QColor(selected_ ? "#50c4f8" : "#22313d"), selected_ ? 2 : 1));
  painter.setBrush(Qt::NoBrush);
  painter.drawPath(aperture);
}
}  // namespace rtc_client::ui
