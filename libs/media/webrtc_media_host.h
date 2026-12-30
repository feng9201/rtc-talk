// Copyright (c) 2026 rtc-rk-win contributors.
/** @file webrtc_media_host.h
 *  @brief Private SDK resource owner shared by media paths on one owner thread.
 */
#ifndef RTC_RK_CLIENT_MEDIA_WEBRTC_MEDIA_HOST_H_
#define RTC_RK_CLIENT_MEDIA_WEBRTC_MEDIA_HOST_H_
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>
#include "api/audio/audio_device.h"
#include "api/peer_connection_interface.h"
#include "api/scoped_refptr.h"
#include "capture_device.h"
#include "output_only_device.h"
#include "rtc_base/thread.h"
#include "rtc_client/media/audio_path_gate.h"
#include "rtc_client/media/receiver.h"
#if defined(RTC_H264_DISPLAY)
#include "mpp_video_decoder.h"
#include "rtc_client/video/render_worker.h"
#endif
namespace rtc_client::media {
/** Never process-global. Each path must retain its host until its peer and
 * observers are detached. All methods/destruction run on the media owner,
 * except explicitly marshalled SDK operations. No UI or signaling protocol.
 */
class WebRtcMediaHost final {
 public:
  explicit WebRtcMediaHost(ReceiverOptions options);
  ~WebRtcMediaHost();
  WebRtcMediaHost(const WebRtcMediaHost&) = delete;
  WebRtcMediaHost& operator=(const WebRtcMediaHost&) = delete;
  ReceiveError Initialize();
  std::optional<std::uint64_t> Attach(
      webrtc::scoped_refptr<webrtc::PeerConnectionInterface> peer,
      std::function<void(double)> set_future_track_gain);
  bool Select(std::uint64_t path);
  bool Mute(std::uint64_t path);
  bool ClaimScene(std::uint64_t path);
  bool OwnsScene(std::uint64_t path) const;
  std::optional<std::uint64_t> NextSceneRevision(std::uint64_t path);
  ReceiveError BlankScene(std::uint64_t path);
  ReceiveError ReleaseScene(std::uint64_t path);
  bool WaitBlank(std::uint64_t revision);
  void Detach(std::uint64_t path);
  ReceiveError SetOutputGain(double gain);
  ReceiveError SuspendVideo(bool suspended);
  bool BindVideoSources(std::uint64_t path,
                        const std::vector<std::uint32_t>& sources);
  webrtc::Thread* worker() const { return worker_.get(); }
  webrtc::Thread* signaling() const { return signaling_.get(); }
  webrtc::PeerConnectionFactoryInterface* factory() const {
    return factory_.get();
  }
  webrtc::AudioDeviceModule* device() const { return output_.get(); }
  CaptureSnapshot capture_status() const {
    if (!capture_)
      return {};
    auto result = capture_->capture_snapshot();
    if (result.error != CaptureError::kNone && result.running) {
      capture_->StopRecording();
      result.running = capture_->Recording();
    }
    return result;
  }
#if defined(RTC_H264_DISPLAY)
  const std::shared_ptr<VideoBudget>& video_budget() const {
    return video_budget_;
  }
  const std::shared_ptr<RenderWorker>& renderer() const { return renderer_; }
  const std::shared_ptr<MppDecoderDiagnostics>& decoder_diagnostics() const {
    return decoder_diagnostics_;
  }
#endif
 private:
  struct PeerSlot {
    webrtc::scoped_refptr<webrtc::PeerConnectionInterface> peer;
    std::function<void(double)> future_gain;
  };
  void ApplyGains();
  void Cleanup() noexcept;
  const ReceiverOptions options_;
  bool attempted_ = false, initialized_ = false, worker_started_ = false;
  std::unique_ptr<webrtc::Thread> network_, worker_, signaling_;
  webrtc::scoped_refptr<webrtc::AudioDeviceModule> real_;
  webrtc::scoped_refptr<OutputOnlyDevice> output_;
  webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> factory_;
  webrtc::scoped_refptr<CaptureDevice> capture_;
  AudioPathGate gate_;
  std::uint64_t scene_owner_ = 0, scene_revision_ = 0;
  std::map<std::uint64_t, PeerSlot> peers_;
#if defined(RTC_H264_DISPLAY)
  std::shared_ptr<VideoBudget> video_budget_;
  std::shared_ptr<VideoDecodeGate> decode_gate_;
  std::shared_ptr<RenderWorker> renderer_;
  std::shared_ptr<MppDecoderDiagnostics> decoder_diagnostics_;
#endif
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_WEBRTC_MEDIA_HOST_H_
