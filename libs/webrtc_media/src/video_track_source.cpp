#include "video_track_source.h"
#include "video_send_limits.h"

#include "api/video/i420_buffer.h"
#include "api/video/video_frame.h"
#include "rtc_base/time_utils.h"
#include "third_party/libyuv/include/libyuv/convert.h"

#include <utility>

namespace rtcwin::webrtc_media {

CameraVideoTrackSource::CameraVideoTrackSource()
    : webrtc::AdaptedVideoTrackSource(2) {
  // Inactive/unconstrained sinks must not lift the publication frame-rate cap.
  video_adapter()->OnOutputFormatRequest(std::nullopt, std::nullopt,
                                         kVideoMaxFps);
}

bool CameraVideoTrackSource::PushFrame(const VideoFrameData& frame) {
  if (frame.width <= 0 || frame.height <= 0 || frame.data_y == nullptr ||
      frame.data_u == nullptr || frame.data_v == nullptr ||
      frame.stride_y < frame.width ||
      frame.stride_u < (frame.width + 1) / 2 ||
      frame.stride_v < (frame.width + 1) / 2 ||
      (frame.width & 1) != 0 || (frame.height & 1) != 0) {
    return false;
  }

  // Use a monotonic clock: camera timestamps can reset when capture restarts.
  const std::int64_t timestamp_us = webrtc::TimeMicros();
  int width, height, crop_width, crop_height, crop_x, crop_y;
  if (!AdaptFrame(frame.width, frame.height, timestamp_us, &width, &height,
                  &crop_width, &crop_height, &crop_x, &crop_y)) {
    return true;  // An intentional skip must not become a camera format error.
  }

  webrtc::scoped_refptr<webrtc::I420Buffer> buffer =
      webrtc::I420Buffer::Create(frame.width, frame.height);
  if (!buffer) return false;
  libyuv::I420Copy(frame.data_y, frame.stride_y, frame.data_u, frame.stride_u,
                   frame.data_v, frame.stride_v, buffer->MutableDataY(),
                   buffer->StrideY(), buffer->MutableDataU(),
                   buffer->StrideU(), buffer->MutableDataV(),
                   buffer->StrideV(), frame.width, frame.height);

  if (width != frame.width || height != frame.height ||
      crop_width != frame.width || crop_height != frame.height) {
    auto adapted = webrtc::I420Buffer::Create(width, height);
    if (!adapted) return false;
    adapted->CropAndScaleFrom(*buffer, crop_x, crop_y, crop_width, crop_height);
    buffer = std::move(adapted);
  }
  webrtc::VideoFrame video =
      webrtc::VideoFrame::Builder()
          .set_video_frame_buffer(buffer)
          .set_timestamp_us(timestamp_us)
          .build();
  frames_.fetch_add(1, std::memory_order_relaxed);
  OnFrame(video);
  return true;
}

}  // namespace rtcwin::webrtc_media
