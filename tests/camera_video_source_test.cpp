#include "video_track_source.h"

#include "api/make_ref_counted.h"
#include "api/video/video_frame.h"
#include "rtc_base/time_utils.h"

#include <cstdint>
#include <iostream>
#include <limits>
#include <vector>

namespace {

class TestClock final : public webrtc::ClockInterface {
 public:
  TestClock() : previous_(webrtc::SetClockForTesting(this)) {}
  ~TestClock() override { webrtc::SetClockForTesting(previous_); }
  int64_t TimeNanos() const override { return now_ns_; }
  void Advance(int fps) { now_ns_ += 1000000000LL / fps; }

 private:
  int64_t now_ns_ = 1000000000LL;
  webrtc::ClockInterface* previous_;
};

class Sink final : public webrtc::VideoSinkInterface<webrtc::VideoFrame> {
 public:
  void OnFrame(const webrtc::VideoFrame& frame) override {
    valid = valid && frame.timestamp_us() > last_timestamp &&
            frame.width() % 2 == 0 && frame.height() % 2 == 0;
    auto pixels = frame.video_frame_buffer()->ToI420();
    valid = valid && pixels && pixels->DataY()[0] == 96 &&
            pixels->DataU()[0] == 128 && pixels->DataV()[0] == 128;
    last_timestamp = frame.timestamp_us();
    width = frame.width();
    height = frame.height();
    ++frames;
  }

  bool valid = true;
  int frames = 0;
  int width = 0;
  int height = 0;
  int64_t last_timestamp = 0;
};

bool Check(bool ok, const char* message) {
  if (!ok) std::cerr << "FAIL: " << message << '\n';
  return ok;
}

}  // namespace

int main() {
  TestClock clock;
  auto source = webrtc::make_ref_counted<
      rtcwin::webrtc_media::CameraVideoTrackSource>();
  webrtc::VideoSourceInterface<webrtc::VideoFrame>* input = source.get();
  Sink sink;
  Sink passive;
  constexpr int width = 640;
  constexpr int height = 360;
  std::vector<uint8_t> y(width * height, 96);
  std::vector<uint8_t> uv(width * height / 4, 128);
  rtcwin::webrtc_media::VideoFrameData frame;
  frame.width = width;
  frame.height = height;
  frame.stride_y = width;
  frame.stride_u = frame.stride_v = width / 2;
  frame.data_y = y.data();
  frame.data_u = frame.data_v = uv.data();
  // Device timestamps may repeat; adaptation must use the normalized clock.
  frame.timestamp_us = 1;
  const auto feed = [&](int count, int fps) {
    for (int i = 0; i < count; ++i) {
      if (!source->PushFrame(frame)) return false;
      clock.Advance(fps);
    }
    return true;
  };

  webrtc::VideoSinkWants wants;
  wants.is_active = true;
  wants.max_framerate_fps = 15;
  input->AddOrUpdateSink(&sink, wants);
  if (!feed(120, 30) ||
      !Check(sink.frames >= 59 && sink.frames <= 61,
             "30 fps input must produce 15 fps, without queueing")) return 1;
  std::cout << "30 fps input: " << sink.frames << "/120 delivered\n";

  // A passive/unconstrained sink must not override the source's 15 fps cap.
  webrtc::VideoSinkWants unlimited;
  input->AddOrUpdateSink(&passive, unlimited);
  const int before = sink.frames;
  if (!feed(120, 30) ||
      !Check(sink.frames - before >= 59 && sink.frames - before <= 61,
             "multiple sinks must preserve the 15 fps source cap")) return 2;
  input->RemoveSink(&passive);

  wants.max_framerate_fps = 10;
  wants.max_pixel_count = 320 * 180;
  input->AddOrUpdateSink(&sink, wants);
  const int before_lower = sink.frames;
  if (!feed(120, 30) ||
      !Check(sink.frames - before_lower >= 39 &&
                 sink.frames - before_lower <= 41 &&
                 sink.width * sink.height <= 320 * 180 && sink.valid,
             "lower sink fps and resolution must take effect")) return 3;

  wants.max_framerate_fps = std::numeric_limits<int>::max();
  wants.max_pixel_count = std::numeric_limits<int>::max();
  input->AddOrUpdateSink(&sink, wants);
  const int before_slow = sink.frames;
  if (!feed(20, 5) ||
      !Check(sink.frames - before_slow == 20 && sink.width == width &&
                 sink.height == height && sink.valid,
             "slow input must remain intact when constraints are relaxed")) return 4;

  input->RemoveSink(&sink);
  const auto delivered = source->frames();
  if (!feed(10, 30) ||
      !Check(source->frames() == delivered,
             "no interested sinks is a successful skip, not a format error")) return 5;
  frame.stride_y = width - 1;
  if (!Check(!source->PushFrame(frame), "invalid stride must still fail")) return 6;
  std::cout << "camera_video_source_test: PASS\n";
  return 0;
}
