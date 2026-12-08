// Copyright (c) 2026 rtc-rk-win contributors.
/** @file mpp_video_decoder.h
 *  @brief M146 H.264 decoder factory and safe native-frame extraction.
 */
#ifndef RTC_RK_CLIENT_MEDIA_MPP_VIDEO_DECODER_H_
#define RTC_RK_CLIENT_MEDIA_MPP_VIDEO_DECODER_H_
#include <atomic>
#include <cstdint>
#include <memory>
#include "api/video/video_frame_buffer.h"
#include "api/video_codecs/video_decoder_factory.h"
#include "rtc_client/media/video_decode_gate.h"
#include "rtc_client/video/budget.h"
#include "rtc_client/video/frame.h"
namespace rtc_client::media {
struct MppDecoderDiagnostics {
  std::atomic<std::uint64_t> created{0}, configured{0}, inputs{0}, outputs{0},
      faults{0};
  std::atomic<int> code{0}, native_code{0};
};
/** Configure/Decode/Release follow the SDK owner lifecycle. Never destroy or
 * Release the decoder from its output callback; callbacks finish before an
 * owner-thread Release returns. The callback must outlive registration.
 * Native output has no I420 conversion path; receive sinks must not request
 * software cropping/rotation or a software encoder fallback.
 */
std::unique_ptr<webrtc::VideoDecoderFactory> CreateMppVideoDecoderFactory(
    std::shared_ptr<VideoBudget> budget,
    std::shared_ptr<MppDecoderDiagnostics> diagnostics = nullptr,
    std::shared_ptr<VideoDecodeGate> gate = nullptr);
/** Returns null for any buffer not created by this factory. No RTTI/cast. */
std::shared_ptr<const DecodedFrame> MppFrameFromBuffer(
    const webrtc::VideoFrameBuffer* buffer);
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_MPP_VIDEO_DECODER_H_
