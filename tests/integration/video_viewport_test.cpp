// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_viewport_test.cpp
 *  @brief Actual backing-store alpha, geometry clipping and stale-state guard.
 */
#include "video_viewport.h"
#include <QApplication>
#include <QImage>
#include <QLabel>
#include <QPainter>
#include <QWidget>
#include "test.h"
int main(int argc, char** argv) {
  QApplication application(argc, argv);
  return TestMain([&] {
    QWidget root;
    root.setObjectName("test-root");
    root.setStyleSheet("QWidget#test-root { background:#17252e; }");
    root.resize(420, 320);
    CHECK(rtc_client::ui::EnableVideoWindowAlpha(&root));
    QWidget panel(&root);
    panel.setGeometry(280, 40, 100, 220);
    panel.setAutoFillBackground(true);
    QWidget clip(&root);
    clip.setGeometry(40, 40, 220, 220);
    rtc_client::ui::VideoViewport video("Name", "peer", &clip);
    video.setGeometry(0, 0, 200, 200);
    root.show();
    application.processEvents();
    auto alpha = [&](int x, int y) {
      QImage image(root.size(), QImage::Format_ARGB32_Premultiplied);
      image.fill(Qt::transparent);
      root.render(&image);
      return qAlpha(image.pixel(x, y));
    };
    CHECK(alpha(140, 120) == 255);
    CHECK(video.SetPresentation(
        1, rtc_client::ui::VideoPresentation::kPresenting));
    CHECK(alpha(140, 120) == 0);
    const auto* name = video.findChild<QLabel*>("video-peer-name");
    CHECK(name && name->x() == 12 && name->y() == 12 &&
          name->width() < video.width());
    CHECK(!video.findChild<QLabel*>("video-peer-uid"));
    CHECK(alpha(140, 215) == 0);  // No bottom-wide name/UID band.

    CHECK(alpha(300, 120) == 255);
    CHECK(video.SetPresentation(
        2, rtc_client::ui::VideoPresentation::kUnavailable));
    CHECK(alpha(140, 120) == 255);
    CHECK(!video.SetPresentation(
        1, rtc_client::ui::VideoPresentation::kPresenting));
    video.move(150, 0);
    const auto geometry = video.geometry_snapshot();
    CHECK(geometry.visible && geometry.global_rect.width() == 200 &&
          geometry.global_clip.width() == 70);
    clip.hide();
    CHECK(!video.geometry_snapshot().visible);
    CHECK(!rtc_client::ui::EnableVideoWindowAlpha(&root));
  });
}
