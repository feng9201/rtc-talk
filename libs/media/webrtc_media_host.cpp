// Copyright (c) 2026 rtc-rk-win contributors.
/** @file webrtc_media_host.cpp
 *  @brief Single ADM/factory/thread set, global video budget and audio gates.
 */
#include "webrtc_media_host.h"
#include <chrono>
#include <cstdio>
#include <limits>
#include <thread>
#include <utility>
#include "api/audio/create_audio_device_module.h"
#include "api/audio_codecs/audio_decoder_factory_template.h"
#include "api/audio_codecs/audio_encoder_factory_template.h"
#include "api/audio_codecs/opus/audio_decoder_opus.h"
#include "api/audio_codecs/opus/audio_encoder_opus.h"
#include "api/create_modular_peer_connection_factory.h"
#include "api/enable_media.h"
#include "api/environment/environment_factory.h"
#include "api/make_ref_counted.h"
#include "api/rtp_transceiver_interface.h"
#include "api/video_codecs/video_decoder_factory_template.h"
#include "api/video_codecs/video_decoder_factory_template_libvpx_vp8_adapter.h"
#include "capture_device.h"
#include "rtc_base/logging.h"
#include "webrtc_output_inventory.h"
namespace rtc_client::media {
namespace {
void ApplyPeerGain(webrtc::PeerConnectionInterface& peer, double gain) {
  for (const auto& transceiver : peer.GetTransceivers()) {
    const auto track = transceiver->receiver()->track();
    if (track && track->kind() == "audio") {
      const auto source =
          static_cast<webrtc::AudioTrackInterface*>(track.get())->GetSource();
      if (source) {
        source->SetVolume(gain);
      }
    }
  }
}
}  // namespace
WebRtcMediaHost::WebRtcMediaHost(ReceiverOptions options)
    : options_(std::move(options)) {}
WebRtcMediaHost::~WebRtcMediaHost() {
  Cleanup();
}
ReceiveError WebRtcMediaHost::Initialize() {
  if (attempted_) {
    return initialized_ ? ReceiveError::kNone : ReceiveError::kInternal;
  }
  attempted_ = true;
  if (!gate_.SetMasterGain(options_.output.gain)) {
    return ReceiveError::kInvalidArgument;
  }
  webrtc::LogMessage::LogToDebug(webrtc::LS_NONE);
  network_ = webrtc::Thread::CreateWithSocketServer();
  worker_ = webrtc::Thread::Create();
  signaling_ = webrtc::Thread::Create();
  if (!network_ || !worker_ || !signaling_) {
    return ReceiveError::kInternal;
  }
  network_->SetName("rtc-recv-network", nullptr);
  worker_->SetName("rtc-recv-worker", nullptr);
  signaling_->SetName("rtc-recv-signal", nullptr);
  if (!network_->Start()) {
    return ReceiveError::kInternal;
  }
  worker_started_ = worker_->Start();
  if (!worker_started_ || !signaling_->Start()) {
    return ReceiveError::kInternal;
  }
  const auto environment = webrtc::CreateEnvironment();
  const auto selected = worker_->BlockingCall([&]() -> ReceiveError {
    try {
      real_ = webrtc::CreateAudioDeviceModule(
          environment, webrtc::AudioDeviceModule::kLinuxAlsaAudio);
      if (!real_ || real_->Init() != 0) {
        return ReceiveError::kDevice;
      }
      const auto available = Enumerate(*real_);
      if (available.error != ReceiveError::kNone) {
        return available.error;
      }
      int match = -1;
      for (const auto& entry : available.entries) {
        if (entry.device.identity == options_.output.identity) {
          if (match != -1) {
            return ReceiveError::kDevice;
          }  // Ambiguous names aren't identities.
          match = entry.sdk_index;
        }
      }
      if (match < 0) {
        return ReceiveError::kDevice;
      }
      if (options_.capture) {
        capture_ = webrtc::make_ref_counted<CaptureDevice>(
            real_, static_cast<std::uint16_t>(match), options_.output.channels,
            options_.output.identity, options_.capture->identity,
            options_.capture_gate ? options_.capture_gate
                                  : std::make_shared<MicrophoneGate>());
        output_ = capture_;
      } else {
        output_ = webrtc::make_ref_counted<OutputOnlyDevice>(
            real_, static_cast<std::uint16_t>(match), options_.output.channels,
            options_.output.identity);
      }
      return output_->Init() == 0 ? ReceiveError::kNone : ReceiveError::kDevice;
    } catch (...) {
      return ReceiveError::kInternal;
    }
  });
  if (selected != ReceiveError::kNone) {
    return selected;
  }
  webrtc::PeerConnectionFactoryDependencies dependencies;
  dependencies.env = environment;
  dependencies.network_thread = network_.get();
  dependencies.worker_thread = worker_.get();
  dependencies.signaling_thread = signaling_.get();
  dependencies.adm = output_;
  dependencies.audio_encoder_factory =
      webrtc::CreateAudioEncoderFactory<webrtc::AudioEncoderOpus>();
  dependencies.audio_decoder_factory =
      webrtc::CreateAudioDecoderFactory<webrtc::AudioDecoderOpus>();
  // M146 needs a nonempty receive decoder factory even before rejecting
  // mixed-offer video. This is parsing support, never video playback.
#if defined(RTC_H264_DISPLAY)
  if (options_.video) {
    // Two active network tracks and one bounded retiring pool. Admission
    // charges actual MPP storage; it does not infer bytes from visible size.
    VideoLimits limits;
    limits.streams = 3;  // Two active tracks plus one retiring pool.
    limits.pixels_per_second *= 3;
    limits.bytes = 192ULL * 1024 * 1024;
    video_budget_ = std::make_shared<VideoBudget>(limits);
    renderer_ = RenderWorker::Create(options_.generation,
                                     MakeWaylandRenderPort(*options_.video));
    decoder_diagnostics_ = std::make_shared<MppDecoderDiagnostics>();
    decode_gate_ = std::make_shared<VideoDecodeGate>();
    dependencies.video_decoder_factory = CreateMppVideoDecoderFactory(
        video_budget_, decoder_diagnostics_, decode_gate_);
  } else
#endif
  {
    dependencies.video_decoder_factory =
        std::make_unique<webrtc::VideoDecoderFactoryTemplate<
            webrtc::LibvpxVp8DecoderTemplateAdapter>>();
  }
  webrtc::EnableMedia(dependencies);
  factory_ =
      webrtc::CreateModularPeerConnectionFactory(std::move(dependencies));
  if (!factory_) {
    return ReceiveError::kInternal;
  }

  initialized_ = true;
  return ReceiveError::kNone;
}
ReceiveError WebRtcMediaHost::SuspendVideo(bool suspended) {
#if defined(RTC_H264_DISPLAY)
  if (decode_gate_) {
    if (!suspended) {
      decode_gate_->Resume();
      return ReceiveError::kNone;
    }
    decode_gate_->Pause();
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
    while (!decode_gate_->drained()) {
      if ((options_.cancelled && options_.cancelled->load()) ||
          std::chrono::steady_clock::now() >= deadline) {
        for (const auto& pending : decode_gate_->Pending()) {
          std::fprintf(stderr, "rtc.decode.pause timeout path=%llu stage=%u\n",
                       static_cast<unsigned long long>(pending.first),
                       pending.second);
        }
        return ReceiveError::kTimeout;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
  }
#else
  (void)suspended;
#endif
  return ReceiveError::kNone;
}
std::optional<std::uint64_t> WebRtcMediaHost::Attach(
    webrtc::scoped_refptr<webrtc::PeerConnectionInterface> peer,
    std::function<void(double)> set_future_track_gain) {
  if (!initialized_ || !peer || !set_future_track_gain) {
    return std::nullopt;
  }
  const auto path = gate_.Add();
  if (!path) {
    return std::nullopt;
  }
  try {
    peers_.emplace(*path,
                   PeerSlot{std::move(peer), std::move(set_future_track_gain)});
    signaling_->BlockingCall([this, path] {
      auto& slot = peers_.at(*path);
      slot.future_gain(0);
      ApplyPeerGain(*slot.peer, 0);
    });
  } catch (...) {
    Detach(*path);
    throw;
  }
  // M146 initializes its media engine on first Peer reference, not factory
  // creation. Only now has RegisterAudioCallback supplied a live transport.
  if (capture_)
    worker_->BlockingCall([this] { capture_->StartRecording(); });
  return path;
}
bool WebRtcMediaHost::Select(std::uint64_t path) {
  if (peers_.count(path) == 0) {
    return false;
  }
#if defined(RTC_H264_DISPLAY)
  if (decode_gate_ && !decode_gate_->Select(path)) {
    return false;
  }
#endif
  if (!gate_.Select(path)) {
    return false;
  }
  ApplyGains();
  return true;
}
bool WebRtcMediaHost::Mute(std::uint64_t path) {
  if (!gate_.Silence(path)) {
    return false;
  }
  ApplyGains();
  return true;
}
bool WebRtcMediaHost::ClaimScene(std::uint64_t path) {
  if (peers_.count(path) == 0 || (scene_owner_ != 0 && scene_owner_ != path)) {
    return false;
  }
  scene_owner_ = path;
  return true;
}
bool WebRtcMediaHost::OwnsScene(std::uint64_t path) const {
  return path != 0 && scene_owner_ == path && peers_.count(path) != 0;
}
std::optional<std::uint64_t> WebRtcMediaHost::NextSceneRevision(
    std::uint64_t path) {
  if (!OwnsScene(path) ||
      scene_revision_ == std::numeric_limits<std::uint64_t>::max())
    return std::nullopt;
  return ++scene_revision_;
}
bool WebRtcMediaHost::WaitBlank(std::uint64_t revision) {
#if defined(RTC_H264_DISPLAY)
  if (renderer_) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::milliseconds(750);
    do {
      const auto state = renderer_->snapshot();
      if (state.closed) {
        return false;
      }
      if (state.applied_revision == revision && state.presenter.inflight == 0 &&
          state.presenter.importing == 0)
        return true;
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    } while (std::chrono::steady_clock::now() < deadline);
    const auto last = renderer_->snapshot();
    std::fprintf(stderr,
                 "rtc.video.blank timeout applied=%llu expected=%llu "
                 "inflight=%zu importing=%zu released=%llu\n",
                 static_cast<unsigned long long>(last.applied_revision),
                 static_cast<unsigned long long>(revision),
                 last.presenter.inflight, last.presenter.importing,
                 static_cast<unsigned long long>(last.presenter.released));
    return false;
  }
#else
  (void)revision;
#endif
  return true;
}
ReceiveError WebRtcMediaHost::BlankScene(std::uint64_t path) {
  const auto revision = NextSceneRevision(path);
  if (!revision) {
    return ReceiveError::kInvalidArgument;
  }
#if defined(RTC_H264_DISPLAY)
  if (renderer_ && !renderer_->SetScene({options_.generation, *revision, {}}))
    return ReceiveError::kDevice;
#endif
  return WaitBlank(*revision) ? ReceiveError::kNone : ReceiveError::kTimeout;
}
ReceiveError WebRtcMediaHost::ReleaseScene(std::uint64_t path) {
  if (!OwnsScene(path)) {
    return ReceiveError::kNone;
  }
  const auto error = BlankScene(path);
  if (error == ReceiveError::kNone) {
    scene_owner_ = 0;
  }
  // On failure keep ownership: a later path cannot take a still-live scene.
  return error;
}
void WebRtcMediaHost::ApplyGains() {
  signaling_->BlockingCall([this] {
    // Mute every old route before opening the selected route. Future OnTrack
    // callbacks share this signaling executor and inherit the same gate.
    for (auto& entry : peers_) {
      entry.second.future_gain(0);
      ApplyPeerGain(*entry.second.peer, 0);
    }
    for (auto& entry : peers_) {
      const auto gain = gate_.Gain(entry.first);
      if (gain > 0) {
        entry.second.future_gain(gain);
        ApplyPeerGain(*entry.second.peer, gain);
      }
    }
  });
}
bool WebRtcMediaHost::BindVideoSources(
    std::uint64_t path, const std::vector<std::uint32_t>& sources) {
#if defined(RTC_H264_DISPLAY)
  return !decode_gate_ || decode_gate_->Bind(path, sources);
#else
  (void)path;
  (void)sources;
  return true;
#endif
}
void WebRtcMediaHost::Detach(std::uint64_t path) {
  if (peers_.count(path) != 0) {
    Mute(path);
  }
  (void)ReleaseScene(path);
  const auto found = peers_.find(path);
  if (found != peers_.end()) {
    signaling_->BlockingCall([&] {
      found->second.future_gain(0);
      ApplyPeerGain(*found->second.peer, 0);
      found->second.peer->Close();
    });
    peers_.erase(found);
  }
  gate_.Remove(path);
#if defined(RTC_H264_DISPLAY)
  if (decode_gate_) {
    decode_gate_->Unbind(path);
  }
#endif
}
ReceiveError WebRtcMediaHost::SetOutputGain(double gain) {
  if (!gate_.SetMasterGain(gain)) {
    return ReceiveError::kInvalidArgument;
  }
  try {
    if (!initialized_) {
      return ReceiveError::kInternal;
    }
    ApplyGains();
    return ReceiveError::kNone;
  } catch (...) {
    return ReceiveError::kInternal;
  }
}
void WebRtcMediaHost::Cleanup() noexcept {
  if (options_.capture_gate)
    options_.capture_gate->Close();
  // AudioTransport belongs to the factory. Quiesce input before destroying it.
  if (worker_started_ && capture_)
    worker_->BlockingCall([this] { capture_->StopRecording(); });
  while (!peers_.empty()) {
    Detach(peers_.begin()->first);
  }
  factory_ = nullptr;
#if defined(RTC_H264_DISPLAY)
  // All peer production stops before compositor drain. RenderWorker destruction
  // joins actual port destruction; this is not a bounded-close guarantee.
  if (renderer_) {
    renderer_->Close();
    renderer_.reset();
  }
  video_budget_.reset();
  decoder_diagnostics_.reset();
#endif
  if (worker_started_) {
    worker_->BlockingCall([this] {
      if (real_) {
        real_->StopPlayout();
        real_->Terminate();
      }
      capture_ = nullptr;
      output_ = nullptr;
      real_ = nullptr;
    });
  }
  if (signaling_) {
    signaling_->Stop();
  }
  if (worker_) {
    worker_->Stop();
  }
  if (network_) {
    network_->Stop();
  }
}
}  // namespace rtc_client::media
