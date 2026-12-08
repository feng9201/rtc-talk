// Copyright (c) 2026 rtc-rk-win contributors.
/** @file mpp_webrtc_device_test.cpp
 *  @brief Real M146 decoder factory -> MPP -> retained native frame callback.
 */
#include <fcntl.h>
#include <chrono>
#include <condition_variable>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>
#include "api/environment/environment_factory.h"
#include "api/video/encoded_image.h"
#include "api/video/video_frame.h"
#include "modules/video_coding/include/video_error_codes.h"
#include "mpp_video_decoder.h"
#if defined(RTC_TEST_WAYLAND_CHAIN)
#include <thread>
#include "native_video_sink.h"
#include "rtc_client/video/render_worker.h"
#endif
#include "test.h"
namespace {
class Callback final : public webrtc::DecodedImageCallback {
 public:
  int32_t Decoded(webrtc::VideoFrame& frame) override {
    std::lock_guard<std::mutex> lock(mutex);
    buffers.push_back(frame.video_frame_buffer());
    timestamps.push_back(frame.rtp_timestamp());
    condition.notify_one();
    return 0;
  }
  std::mutex mutex;
  std::condition_variable condition;
  std::vector<webrtc::scoped_refptr<webrtc::VideoFrameBuffer>> buffers;
  std::vector<std::uint32_t> timestamps;
};
}  // namespace
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 2);
    std::ifstream input(argv[1], std::ios::binary | std::ios::ate);
    CHECK(input.good());
    const auto size = input.tellg();
    CHECK(size > 0 && size < 4 * 1024 * 1024);
    std::string bytes(static_cast<std::size_t>(size), '\0');
    input.seekg(0);
    input.read(bytes.data(), size);
    CHECK(input.good());
    auto budget = std::make_shared<rtc_client::VideoBudget>();
    auto gate = std::make_shared<rtc_client::media::VideoDecodeGate>();
    auto factory =
        rtc_client::media::CreateMppVideoDecoderFactory(budget, nullptr, gate);
    CHECK(factory);
    const auto formats = factory->GetSupportedFormats();
    CHECK(formats.size() == 4);
    const auto environment = webrtc::CreateEnvironment();
    CHECK(!factory->Create(environment, webrtc::SdpVideoFormat("VP8")));
    CHECK(factory->QueryCodecSupport(formats[0], false).is_power_efficient);
    CHECK(!factory->QueryCodecSupport(formats[0], true).is_supported);
    const webrtc::SdpVideoFormat lower_level(
        "H264", {{"profile-level-id", "42e01f"},
                 {"packetization-mode", "1"},
                 {"level-asymmetry-allowed", "1"}});
    CHECK(factory->QueryCodecSupport(lower_level, false).is_supported);
    auto decoder = factory->Create(environment, lower_level);
    CHECK(decoder);
    Callback callback;
    CHECK(decoder->RegisterDecodeCompleteCallback(&callback) == 0);
    webrtc::VideoDecoder::Settings settings;
    settings.set_codec_type(webrtc::kVideoCodecH264);
    CHECK(decoder->Configure(settings));
    CHECK(decoder->GetDecoderInfo().implementation_name == "RK MPP H264");
    webrtc::EncodedImage image;
    image.SetEncodedData(webrtc::EncodedImageBuffer::Create(
        reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size()));
    image.SetFrameType(webrtc::VideoFrameType::kVideoFrameKey);
    image.SetRtpTimestamp(12344);
    gate->Pause();
    CHECK(decoder->Decode(image, 0) == WEBRTC_VIDEO_CODEC_NO_OUTPUT);
    {
      std::lock_guard<std::mutex> lock(callback.mutex);
      CHECK(callback.buffers.empty());
    }
    CHECK(budget->usage().streams == 0);
    gate->Resume();
    image.SetRtpTimestamp(12345);
    CHECK(decoder->Decode(image, 0) == WEBRTC_VIDEO_CODEC_OK);
    image.SetRtpTimestamp(12346);
    CHECK(decoder->Decode(image, 0) == WEBRTC_VIDEO_CODEC_OK);
    {
      std::unique_lock<std::mutex> lock(callback.mutex);
      CHECK(callback.condition.wait_for(lock, std::chrono::seconds(5), [&] {
        return !callback.buffers.empty();
      }));
    }
    CHECK(decoder->Release() == WEBRTC_VIDEO_CODEC_OK);
    CHECK(decoder->Decode(image, 0) == WEBRTC_VIDEO_CODEC_UNINITIALIZED);
    auto frame =
        rtc_client::media::MppFrameFromBuffer(callback.buffers.front().get());
    CHECK(frame && frame->description().width == 320 &&
          frame->description().height == 240);
    CHECK(frame->description().rtp_timestamp == callback.timestamps.front());
    CHECK(fcntl(frame->description().fd, F_GETFD) >= 0);
    CHECK(!rtc_client::media::MppFrameFromBuffer(nullptr));
    std::cout << "M146 -> RK MPP H264 -> native " << frame->description().width
              << 'x' << frame->description().height
              << " RTP=" << frame->description().rtp_timestamp
              << " retained after Release\n";
#if defined(RTC_TEST_WAYLAND_CHAIN)
    {
      std::shared_ptr<rtc_client::RenderWorker> renderer =
          rtc_client::RenderWorker::Create(7,
                                           rtc_client::MakeWaylandRenderPort(
                                               {1920, 1080, "/run/wayland-0"}));
      CHECK(renderer);
      const rtc_client::RenderView view{
          1, "3", "fixture-producer", "fixture-member", {100, 100, 320, 240}};
      CHECK(renderer->SetScene({7, 1, {view}}));
      rtc_client::media::NativeVideoSink sink(renderer, 1, view);
      const auto sdk_frame =
          webrtc::VideoFrame::Builder()
              .set_video_frame_buffer(callback.buffers.front())
              .set_rtp_timestamp(callback.timestamps.front())
              .build();
      sink.OnFrame(sdk_frame);
      CHECK(sink.snapshot().accepted == 1);
      const auto deadline =
          std::chrono::steady_clock::now() + std::chrono::seconds(2);
      while (!renderer->snapshot().views[0].committed &&
             !renderer->snapshot().closed &&
             std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      CHECK(renderer->snapshot().views[0].committed);
      // Decoder production was stopped above; no Qt aperture exists in this
      // component test. Close must drain and destroy the actual Wayland port.
      renderer->Close();
      while (!renderer->snapshot().closed &&
             std::chrono::steady_clock::now() < deadline) {
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
      }
      CHECK(renderer->snapshot().closed);
      CHECK(renderer->snapshot().presenter.status ==
            rtc_client::PresentStatus::kOk);
      CHECK(renderer->snapshot().presenter.released == 1 &&
            renderer->snapshot().presenter.inflight == 0);
      sink.OnFrame(sdk_frame);
      CHECK(sink.snapshot().rejected == 1);
      renderer.reset();
      std::cout << "M146 native sink -> render owner -> Wayland commit ack "
                   "and compositor release confirmed\n";
    }
#endif
    frame.reset();
    callback.buffers.clear();
    CHECK(budget->usage().streams == 0);
  });
}
