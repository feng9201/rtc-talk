// Copyright (c) 2026 rtc-rk-win contributors.
/** @file webrtc_receiver.cpp
 *  @brief Isolated M146 receive-only Opus backend with a pinned real output.
 */
#include <cmath>
#include "rtc_client/media/media_context.h"
#include "rtc_client/media/receiver.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <future>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "api/audio/audio_device.h"
#include "api/audio/create_audio_device_module.h"
#include "api/audio_codecs/audio_decoder_factory_template.h"
#include "api/audio_codecs/audio_encoder_factory_template.h"
#include "api/audio_codecs/opus/audio_decoder_opus.h"
#include "api/audio_codecs/opus/audio_encoder_opus.h"
#include "api/create_modular_peer_connection_factory.h"
#include "api/enable_media.h"
#include "api/environment/environment.h"
#include "api/environment/environment_factory.h"
#include "api/jsep.h"
#include "api/media_stream_interface.h"
#include "api/video/video_source_interface.h"
#include "pc/session_description.h"
#if defined(RTC_H264_DISPLAY)
#include "mpp_video_decoder.h"
#include "native_video_sink.h"
#endif
#include "api/make_ref_counted.h"
#include "api/peer_connection_interface.h"
#include "api/rtp_transceiver_interface.h"
#include "api/scoped_refptr.h"
#include "api/stats/rtc_stats_collector_callback.h"
#include "api/stats/rtc_stats_report.h"
#include "api/stats/rtcstats_objects.h"
#include "api/video_codecs/video_decoder_factory_template.h"
#include "api/video_codecs/video_decoder_factory_template_libvpx_vp8_adapter.h"
#include "rtc_base/logging.h"
#include "rtc_base/thread.h"

#include "webrtc_media_host.h"
#include "webrtc_output_inventory.h"
#if defined(RTC_VIDEO_STARTUP_TRACE)
#include "rtc_client/logging/video_startup.h"
#endif
#include "rtc_client/media/receive_statistics.h"

namespace rtc_client::media {
namespace {
using Clock = std::chrono::steady_clock;

/** The SDK owns this callback until completion, including after a timeout.
 * It has no receiver pointer and cannot access a destroyed owner.
 */
class ReceiveStatsObserver : public webrtc::RTCStatsCollectorCallback {
 public:
  std::promise<webrtc::scoped_refptr<const webrtc::RTCStatsReport>> result;
  void OnStatsDelivered(
      const webrtc::scoped_refptr<const webrtc::RTCStatsReport>& report)
      override {
    try {
      result.set_value(report);
    } catch (...) { /* SDK callback boundary. */
    }
  }
};

class ApplyDescription : public webrtc::SetSessionDescriptionObserver {
 public:
  std::promise<bool> result;
  void OnSuccess() override { result.set_value(true); }
  void OnFailure(webrtc::RTCError) override { result.set_value(false); }
};

class CreateAnswer : public webrtc::CreateSessionDescriptionObserver {
 public:
  std::promise<std::unique_ptr<webrtc::SessionDescriptionInterface>> result;
  void OnSuccess(webrtc::SessionDescriptionInterface* description) override {
    result.set_value(
        std::unique_ptr<webrtc::SessionDescriptionInterface>(description));
  }
  void OnFailure(webrtc::RTCError) override { result.set_value(nullptr); }
};

class ReceivePeer : public webrtc::PeerConnectionObserver {
 public:
  explicit ReceivePeer(double gain, std::shared_ptr<PeerEventQueue> events = {})
      : gain_(gain), events_(std::move(events)) {}
  void OnSignalingChange(
      webrtc::PeerConnectionInterface::SignalingState) override {}
  void OnDataChannel(
      webrtc::scoped_refptr<webrtc::DataChannelInterface>) override {}
  void OnIceCandidate(const webrtc::IceCandidate* candidate) override {
    if (!events_ || !candidate) {
      return;
    }
    try {
      PeerEvent event;
      event.candidate = {candidate->ToString(), candidate->sdp_mid(),
                         candidate->sdp_mline_index()};
      events_->Push(std::move(event));
    } catch (...) {
      events_->Fail();
    }
  }
  void OnIceGatheringChange(
      webrtc::PeerConnectionInterface::IceGatheringState state) override {
    if (events_ &&
        state == webrtc::PeerConnectionInterface::kIceGatheringComplete) {
      events_->Push({});  // Empty candidate means end of gathering.
    }
  }
  void OnIceSelectedCandidatePairChanged(
      const webrtc::CandidatePairChangeEvent& event) override {
    if (!events_) {
      return;
    }
    const auto& local = event.selected_candidate_pair.local_candidate();
    const auto& remote = event.selected_candidate_pair.remote_candidate();
    const auto path =
        local.is_relay() || remote.is_relay()
            ? PeerIcePath::kRelay
            : local.type() == webrtc::IceCandidateType::kHost &&
                      remote.type() == webrtc::IceCandidateType::kHost
                  ? PeerIcePath::kHost
                  : PeerIcePath::kSrflx;
    ice_path_.store(path);
    PeerEvent value;
    value.kind = PeerEventKind::kSelectedPath;
    value.path = path;
    events_->Push(std::move(value));
  }
  void OnConnectionChange(
      webrtc::PeerConnectionInterface::PeerConnectionState state) override {
    state_.store(state);
    if (events_) {
      PeerEvent event;
      event.kind = PeerEventKind::kTransport;
      event.path = ice_path_.load();
      using State = webrtc::PeerConnectionInterface::PeerConnectionState;
      switch (state) {
        case State::kNew:
        case State::kConnecting:
          event.state = PeerTransportState::kConnecting;
          break;
        case State::kConnected:
          event.state = PeerTransportState::kConnected;
          break;
        case State::kDisconnected:
          event.state = PeerTransportState::kDisconnected;
          break;
        case State::kFailed:
          event.state = PeerTransportState::kFailed;
          break;
        case State::kClosed:
          event.state = PeerTransportState::kClosed;
          break;
      }
      events_->Push(std::move(event));
    }
  }
  void OnTrack(webrtc::scoped_refptr<webrtc::RtpTransceiverInterface>
                   transceiver) override {
    const auto track = transceiver->receiver()->track();
    if (track && track->kind() == "audio") {
      static_cast<webrtc::AudioTrackInterface*>(track.get())
          ->GetSource()
          ->SetVolume(gain_);
    }
  }
  webrtc::PeerConnectionInterface::PeerConnectionState state() const {
    return state_.load();
  }
  void SetGain(double gain) { gain_ = gain; }  // SDK signaling thread only.

 private:
  double gain_;
  const std::shared_ptr<PeerEventQueue> events_;
  std::atomic<PeerIcePath> ice_path_{PeerIcePath::kUnknown};
  std::atomic<webrtc::PeerConnectionInterface::PeerConnectionState> state_{
      webrtc::PeerConnectionInterface::PeerConnectionState::kNew};
};

class WebRtcReceiver final : public MediaPath {
 public:
  WebRtcReceiver(ReceiverOptions options, std::shared_ptr<WebRtcMediaHost> host,
                 MediaPathKind kind)
      : options_(std::move(options)),
        kind_(kind),
        peer_events_(kind == MediaPathKind::kP2p
                         ? std::make_shared<PeerEventQueue>()
                         : nullptr),
        observer_(0, peer_events_),
        host_(std::move(host)) {}
  ~WebRtcReceiver() override { Cleanup(); }

  ReceiveError Initialize() {
    const auto initialized = host_->Initialize();
    if (initialized != ReceiveError::kNone) {
      return initialized;
    }
    webrtc::PeerConnectionInterface::RTCConfiguration config;
    config.sdp_semantics = webrtc::SdpSemantics::kUnifiedPlan;
    for (const auto& entry : options_.ice_servers) {
      webrtc::PeerConnectionInterface::IceServer ice;
      ice.urls = entry.urls;
      ice.username = entry.username;
      ice.password = entry.credential;
      config.servers.push_back(std::move(ice));
    }
    auto created = host_->factory()->CreatePeerConnectionOrError(
        config, webrtc::PeerConnectionDependencies(&observer_));
    if (!created.ok()) {
      return ReceiveError::kInternal;
    }
    peer_ = created.MoveValue();
    path_ =
        host_->Attach(peer_, [this](double gain) { observer_.SetGain(gain); });
    if (!path_) {
      return ReceiveError::kInternal;
    }
    return ReceiveError::kNone;
  }

  ReceiveError SuspendVideo(bool suspended) override {
    return host_->SuspendVideo(suspended);
  }
  ReceiveError Activate() override {
    if (!path_ || !host_->ClaimScene(*path_)) {
      return ReceiveError::kInvalidArgument;
    }
    return host_->Select(*path_) ? ReceiveError::kNone
                                 : ReceiveError::kInternal;
  }
  ReceiveError Deactivate() override {
    if (!path_ || !host_->Mute(*path_)) {
      return ReceiveError::kInvalidArgument;
    }
#if defined(RTC_H264_DISPLAY)
    RemoveVideoSink();
    scene_revision_ = 0;
#endif
    return host_->ReleaseScene(*path_);
  }
  ReceiveAnswer CreatePeerOffer(bool video) override {
    if (kind_ != MediaPathKind::kP2p || peer_role_ != PeerRole::kUnset ||
        (video && !options_.video)) {
      return {ReceiveError::kInvalidArgument, {}};
    }
    peer_role_ =
        PeerRole::kOfferer;  // A partially failed negotiation is not reusable.
    try {
      for (int index = 0; index < 3; ++index) {
        webrtc::RtpTransceiverInit init;
        init.direction = index == 0 || video
                             ? webrtc::RtpTransceiverDirection::kRecvOnly
                             : webrtc::RtpTransceiverDirection::kInactive;
        auto added = peer_->AddTransceiver(
            index == 0 ? webrtc::MediaType::AUDIO : webrtc::MediaType::VIDEO,
            init);
        if (!added.ok()) {
          return {ReceiveError::kSdp, {}};
        }
      }
      return MakeLocalDescription(true, Clock::now() + std::chrono::seconds(5));
    } catch (...) {
      return {ReceiveError::kInternal, {}};
    }
  }
  ReceiveError ApplyPeerAnswer(
      const std::string& sdp, const std::vector<RemoteTrack>& tracks) override {
    if (kind_ != MediaPathKind::kP2p || peer_role_ != PeerRole::kOfferer ||
        remote_applied_ || !ValidPeerSdp(sdp)) {
      return ReceiveError::kInvalidArgument;
    }
    try {
      auto description =
          webrtc::CreateSessionDescription(webrtc::SdpType::kAnswer, sdp);
      if (!description) {
        return ReceiveError::kSdp;
      }
#if defined(RTC_H264_DISPLAY)
      if (host_->renderer()) {
        if (!BindVideoSources(*description)) {
          return ReceiveError::kSdp;
        }
        selected_videos_ = SelectVideos(*description, tracks);
        selected_video_ =
            selected_videos_.empty()
                ? std::nullopt
                : std::optional<RemoteTrack>(selected_videos_.front());
        video_statistics_ = {};
        scene_revision_ = 0;
      }
#else
      (void)tracks;
#endif
      auto remote = webrtc::make_ref_counted<ApplyDescription>();
      auto applied = remote->result.get_future();
      peer_->SetRemoteDescription(remote.get(), description.release());
      if (!WaitForResult(applied, Clock::now() + std::chrono::seconds(5))) {
        return ReceiveError::kTimeout;
      }
      if (!applied.get()) {
        return ReceiveError::kSdp;
      }
      remote_applied_ = true;
      remote_sdp_ = sdp;
      peer_routes_ = tracks;
      return ReceiveError::kNone;
    } catch (...) {
      return ReceiveError::kInternal;
    }
  }
  ReceiveError UpdatePeerTracks(
      const std::vector<RemoteTrack>& tracks) override {
    if (!remote_applied_ || tracks.size() != peer_routes_.size()) {
      return ReceiveError::kInvalidArgument;
    }
    // Member notifications may change visibility, never negotiated identities.
    for (std::size_t i = 0; i < tracks.size(); ++i) {
      const auto& a = tracks[i];
      const auto& b = peer_routes_[i];
      if (a.mid != b.mid || a.uid != b.uid || a.kind != b.kind ||
          a.source != b.source || a.producer_id != b.producer_id ||
          a.consumer_id != b.consumer_id) {
        return ReceiveError::kInvalidArgument;
      }
    }
#if defined(RTC_H264_DISPLAY)
    if (host_->renderer()) {
      auto description = webrtc::CreateSessionDescription(
          kind_ == MediaPathKind::kP2p && peer_role_ == PeerRole::kOfferer
              ? webrtc::SdpType::kAnswer
              : webrtc::SdpType::kOffer,
          remote_sdp_);
      if (!description) {
        return ReceiveError::kSdp;
      }
      SelectVisible(*description, tracks);
      scene_revision_ = 0;
    }
#endif
    peer_routes_ = tracks;
    return ReceiveError::kNone;
  }
  ReceiveError AddPeerCandidate(const PeerCandidate& candidate) override {
    if (kind_ != MediaPathKind::kP2p || !remote_applied_ ||
        !ValidPeerCandidate(candidate)) {
      return ReceiveError::kInvalidArgument;
    }
    if (candidate.candidate.empty()) {
      return ReceiveError::kNone;
    }
    try {
      std::unique_ptr<webrtc::IceCandidate> parsed(webrtc::CreateIceCandidate(
          candidate.mid, candidate.mline_index, candidate.candidate, nullptr));
      if (!parsed) {
        return ReceiveError::kSdp;
      }
      auto result = std::make_shared<std::promise<bool>>();
      auto completed = result->get_future();
      peer_->AddIceCandidate(std::move(parsed),
                             [result](webrtc::RTCError error) {
                               try {
                                 result->set_value(error.ok());
                               } catch (...) { /* SDK boundary. */
                               }
                             });
      if (!WaitForResult(completed, Clock::now() + std::chrono::seconds(5))) {
        return ReceiveError::kTimeout;
      }
      return completed.get() ? ReceiveError::kNone : ReceiveError::kSdp;
    } catch (...) {
      return ReceiveError::kInternal;
    }
  }
  PeerEvents TakePeerEvents() override {
    return peer_events_ ? peer_events_->Take() : PeerEvents{};
  }
  ReceiveAnswer Answer(const std::string& offer) override {
    return AnswerWithTracks(offer, {});
  }
  ReceiveAnswer AnswerWithTracks(
      const std::string& offer,
      const std::vector<RemoteTrack>& tracks) override {
    if (kind_ == MediaPathKind::kP2p) {
      if (peer_role_ != PeerRole::kUnset || !ValidPeerSdp(offer)) {
        return {ReceiveError::kInvalidArgument, {}};
      }
      peer_role_ = PeerRole::kAnswerer;
    }
    try {
      if (offer.empty() || offer.size() > 128 * 1024 ||
          offer.find('\0') != std::string::npos) {
        return {ReceiveError::kInvalidArgument, {}};
      }
      auto description =
          webrtc::CreateSessionDescription(webrtc::SdpType::kOffer, offer);
      if (!description) {
        return {ReceiveError::kSdp, {}};
      }
#if defined(RTC_H264_DISPLAY)
      std::vector<RemoteTrack> receive_slots;
      if (host_->renderer()) {
        if (!BindVideoSources(*description)) {
          return {ReceiveError::kSdp, {}};
        }
        receive_slots = SelectVideos(*description, tracks, true);
        const bool preserve = kind_ == MediaPathKind::kSfu && remote_applied_ &&
                              host_->OwnsScene(*path_);
        if (!preserve) {
          RemoveVideoSink();
          if (host_->OwnsScene(*path_) && !BlankVideo()) {
            return {ReceiveError::kDevice, {}};
          }
          video_statistics_ = {};
        }
        SelectVisible(*description, tracks);
        scene_revision_ = 0;
      }
#else
      (void)tracks;
#endif
      const auto deadline = Clock::now() + std::chrono::seconds(5);
      auto remote = webrtc::make_ref_counted<ApplyDescription>();
      auto applied = remote->result.get_future();
      peer_->SetRemoteDescription(remote.get(), description.release());
      if (!WaitForResult(applied, deadline)) {
        return {ReceiveError::kTimeout, {}};
      }
      if (!applied.get()) {
        return {ReceiveError::kSdp, {}};
      }
      for (const auto& transceiver : peer_->GetTransceivers()) {
        const auto track = transceiver->receiver()->track();
        if (!track) {
          continue;
        }
        if (track->kind() == "video") {
#if defined(RTC_H264_DISPLAY)
          if (host_->renderer()) {
            const auto mid = transceiver->mid();
            const auto& eligible = receive_slots;
            const bool selected =
                mid && std::any_of(eligible.begin(), eligible.end(),
                                   [&](const auto& candidate) {
                                     return candidate.mid == *mid;
                                   });
            if (!transceiver->stopped() && !transceiver->stopping() &&
                !transceiver
                     ->SetDirectionWithError(
                         selected ? webrtc::RtpTransceiverDirection::kRecvOnly
                                  : webrtc::RtpTransceiverDirection::kInactive)
                     .ok()) {
              return {ReceiveError::kSdp, {}};
            }
          } else
#endif
              if (!transceiver->stopped() && !transceiver->stopping() &&
                  !transceiver->StopStandard().ok()) {
            return {ReceiveError::kSdp, {}};
          }
        } else if (!transceiver->stopped() && !transceiver->stopping() &&
                   !transceiver
                        ->SetDirectionWithError(
                            webrtc::RtpTransceiverDirection::kRecvOnly)
                        .ok()) {
          return {ReceiveError::kSdp, {}};
        }
      }
      auto answer = MakeLocalDescription(false, deadline);
      if (answer.error == ReceiveError::kNone) {
        remote_applied_ = true;
        remote_sdp_ = offer;
        peer_routes_ = tracks;
      }
      return answer;
    } catch (...) {
      return {ReceiveError::kInternal, {}};
    }
  }

  ReceiveError SetVideoScene(const RenderScene& scene) override {
#if defined(RTC_H264_DISPLAY)
    if (!path_ || !host_->OwnsScene(*path_) || !host_->renderer() ||
        !ValidVideoScene(scene) || scene.generation != options_.generation ||
        scene.revision <= scene_revision_ || scene.views.size() > 2) {
      return ReceiveError::kInvalidArgument;
    }
    for (const auto& view : scene.views) {
      const auto route =
          std::find_if(selected_videos_.begin(), selected_videos_.end(),
                       [&](const auto& track) {
                         return track.mid == view.mid &&
                                track.producer_id == view.producer_id &&
                                track.uid == view.uid;
                       });
      if (route == selected_videos_.end() ||
          static_cast<std::int64_t>(view.rect.x) + view.rect.width >
              options_.video->width ||
          static_cast<std::int64_t>(view.rect.y) + view.rect.height >
              options_.video->height) {
        return ReceiveError::kInvalidArgument;
      }
    }
    auto applied = scene;
    const auto revision = host_->NextSceneRevision(*path_);
    if (!revision) {
      return ReceiveError::kInternal;
    }
    applied.revision = *revision;
    if (!host_->renderer()->SetScene(applied)) {
      return ReceiveError::kDevice;
    }
    scene_revision_ = scene.revision;
    if (scene.views.empty()) {
      RemoveVideoSink();
      return WaitBlank(applied.revision) ? ReceiveError::kNone
                                         : ReceiveError::kTimeout;
    }
    std::vector<webrtc::VideoTrackInterface*> retained;
    for (const auto& view : scene.views) {
      bool attached = false;
      for (const auto& transceiver : peer_->GetTransceivers()) {
        const auto mid = transceiver->mid();
        const auto track = transceiver->receiver()->track();
        if (!mid || *mid != view.mid || !track || track->kind() != "video")
          continue;
        auto* video_track =
            static_cast<webrtc::VideoTrackInterface*>(track.get());
        retained.push_back(video_track);
        const auto existing =
            std::find_if(video_bindings_.begin(), video_bindings_.end(),
                         [&](const auto& binding) {
                           return binding.track.get() == video_track;
                         });
        if (existing != video_bindings_.end()) {
          if (existing->sink->Rebind(applied.revision, view)) {
            attached = true;
            break;
          }
          host_->worker()->BlockingCall([&existing] {
            existing->track->RemoveSink(existing->sink.get());
          });
          video_bindings_.erase(existing);
        }
        VideoBinding binding;
        binding.mid = view.mid;
        binding.producer_id = view.producer_id;
        binding.track = static_cast<webrtc::VideoTrackInterface*>(track.get());
        binding.sink = std::make_unique<NativeVideoSink>(
            host_->renderer(), applied.revision, view);
        video_bindings_.push_back(std::move(binding));
        host_->worker()->BlockingCall([this] {
          auto& current = video_bindings_.back();
          webrtc::VideoSinkWants wants;
          wants.rotation_applied = false;
          current.track->AddOrUpdateSink(current.sink.get(), wants);
          // A newly attached receiver may have missed the publisher's first
          // IDR while its GUI aperture was being prepared. Ask once now rather
          // than waiting for the receive timeout; retained bindings skip this.
          if (auto* source = current.track->GetSource()) {
            source->GenerateKeyFrame();
#if defined(RTC_VIDEO_STARTUP_TRACE)
            logging::EmitVideoStage(logging::VideoStage::kKeyframeRequested,
                                    options_.generation, scene_revision_, 0,
                                    current.mid);
#endif
          }
        });
        attached = true;
        break;
      }
      if (!attached) {
        RemoveVideoSink();
        return ReceiveError::kSdp;
      }
    }
    for (auto binding = video_bindings_.begin();
         binding != video_bindings_.end();) {
      if (std::find(retained.begin(), retained.end(), binding->track.get()) !=
          retained.end()) {
        ++binding;
        continue;
      }
      host_->worker()->BlockingCall(
          [&binding] { binding->track->RemoveSink(binding->sink.get()); });
      binding = video_bindings_.erase(binding);
    }
    return ReceiveError::kNone;
#else
    (void)scene;
    return ReceiveError::kInvalidArgument;
#endif
  }
  VideoReceiveStatus video_status() override {
    VideoReceiveStatus status;
#if defined(RTC_H264_DISPLAY)
    status.route_widths = video_statistics_.route_widths;
    status.route_heights = video_statistics_.route_heights;
    status.all_packets = video_statistics_.all_packets;
    status.all_bytes = video_statistics_.all_bytes;
    status.received_frames = video_statistics_.received_frames;
    status.pli_requests = video_statistics_.pli_requests;
    status.inbound_streams = video_statistics_.inbound_streams;
    status.inbound_available = video_statistics_.inbound_available;
    status.report_received = video_statistics_.report_received;
    status.sink_bound = !video_bindings_.empty();
    status.packets = video_statistics_.packets;
    status.bytes = video_statistics_.bytes;
    status.decoded_frames = video_statistics_.decoded_frames;
    status.width = video_statistics_.width;
    status.height = video_statistics_.height;
    status.statistics_available = video_statistics_.statistics_available;
    if (host_->decoder_diagnostics()) {
      status.decoder_created = host_->decoder_diagnostics()->created.load();
      status.decoder_configured =
          host_->decoder_diagnostics()->configured.load();
      status.decoder_inputs = host_->decoder_diagnostics()->inputs.load();
      status.decoder_outputs = host_->decoder_diagnostics()->outputs.load();
      status.decoder_faults = host_->decoder_diagnostics()->faults.load();
      status.decoder_code = host_->decoder_diagnostics()->code.load();
      status.decoder_native_code =
          host_->decoder_diagnostics()->native_code.load();
    }
    status.enabled = host_->renderer() != nullptr;
    status.selected = selected_video_;
    status.tracks = selected_videos_;
    status.scene_revision = scene_revision_;
    if (host_->renderer() && path_ && host_->OwnsScene(*path_))
      status.renderer = host_->renderer()->snapshot();
    for (const auto& binding : video_bindings_) {
      const auto sink = binding.sink->snapshot();
      status.accepted_frames += sink.accepted;
      status.rejected_frames += sink.rejected;
      status.unsupported_frames += sink.unsupported;
      for (std::size_t i = 0; i < selected_videos_.size(); ++i) {
        if (binding.mid == selected_videos_[i].mid &&
            binding.producer_id == selected_videos_[i].producer_id &&
            sink.width != 0 && sink.height != 0) {
          status.route_widths[i] = sink.width;
          status.route_heights[i] = sink.height;
        }
      }
    }
#endif
    return status;
  }
  ReceiveError SetOutputGain(double gain) override {
    return host_->SetOutputGain(gain);
  }
  ReceiveSnapshot snapshot() override {
    ReceiveSnapshot status;
    try {
      const auto state = observer_.state();
      status.disconnected =
          state ==
          webrtc::PeerConnectionInterface::PeerConnectionState::kDisconnected;
      status.connected =
          state ==
          webrtc::PeerConnectionInterface::PeerConnectionState::kConnected;
      if (state ==
          webrtc::PeerConnectionInterface::PeerConnectionState::kFailed) {
        status.error = ReceiveError::kNetwork;
      }
      for (const auto& transceiver : peer_->GetTransceivers()) {
        const auto track = transceiver->receiver()->track();
        const auto direction = transceiver->current_direction();
        if (track && track->kind() == "audio" &&
            direction == webrtc::RtpTransceiverDirection::kRecvOnly) {
          ++status.audio_tracks;
        }
      }
      host_->worker()->BlockingCall([&] {
        status.playing = host_->device()->Playing();
        status.capture = host_->capture_status();
        status.recording = host_->device()->Recording();
        bool stereo = false;
        if (host_->device()->StereoPlayout(&stereo) != 0) {
          status.error = ReceiveError::kDevice;
        } else {
          status.configured_channels = stereo ? 2 : 1;
          if (status.configured_channels != options_.output.channels) {
            status.error = ReceiveError::kDevice;
          }
        }
      });
      if (status.capture.error != CaptureError::kNone && options_.capture_gate)
        options_.capture_gate->Close();
      if (status.recording && !options_.capture) {
        status.error = ReceiveError::kInternal;
      }
      auto observer = webrtc::make_ref_counted<ReceiveStatsObserver>();
      auto future = observer->result.get_future();
      peer_->GetStats(observer.get());
      if (!WaitForResult(future,
                         Clock::now() + std::chrono::milliseconds(750))) {
        if (status.error == ReceiveError::kNone) {
          status.error = ReceiveError::kTimeout;
        }
      } else {
        const auto report = future.get();
        if (!report) {
          if (status.error == ReceiveError::kNone) {
            status.error = ReceiveError::kInternal;
          }
        } else {
#if defined(RTC_H264_DISPLAY)
          const auto widths = video_statistics_.route_widths;
          const auto heights = video_statistics_.route_heights;
          video_statistics_ = {};
          video_statistics_.route_widths = widths;
          video_statistics_.route_heights = heights;
          video_statistics_.report_received = true;
          video_statistics_.inbound_available = 15;
#endif
          std::vector<AudioStreamStatistics> streams;
          for (const auto* stream :
               report->GetStatsOfType<webrtc::RTCInboundRtpStreamStats>()) {
#if defined(RTC_H264_DISPLAY)
            if (stream->kind.value_or("") == "video") {
              for (std::size_t i = 0; i < selected_videos_.size(); ++i) {
                if (stream->mid.value_or("") == selected_videos_[i].mid &&
                    stream->frame_width && stream->frame_height) {
                  video_statistics_.route_widths[i] = *stream->frame_width;
                  video_statistics_.route_heights[i] = *stream->frame_height;
                }
              }
              ++video_statistics_.inbound_streams;
              if (stream->packets_received)
                video_statistics_.all_packets += *stream->packets_received;
              else
                video_statistics_.inbound_available &= ~1u;
              if (stream->bytes_received)
                video_statistics_.all_bytes += *stream->bytes_received;
              else
                video_statistics_.inbound_available &= ~2u;
              if (stream->frames_received)
                video_statistics_.received_frames += *stream->frames_received;
              else
                video_statistics_.inbound_available &= ~4u;
              if (stream->pli_count)
                video_statistics_.pli_requests += *stream->pli_count;
              else
                video_statistics_.inbound_available &= ~8u;
            }
            if (selected_video_ && stream->kind.value_or("") == "video" &&
                stream->mid.value_or("") == selected_video_->mid) {
              if (stream->packets_received) {
                video_statistics_.packets = *stream->packets_received;
                video_statistics_.statistics_available |= 1;
              }
              if (stream->bytes_received) {
                video_statistics_.bytes = *stream->bytes_received;
                video_statistics_.statistics_available |= 2;
              }
              if (stream->frames_decoded) {
                video_statistics_.decoded_frames = *stream->frames_decoded;
                video_statistics_.statistics_available |= 4;
              }
              if (stream->frame_width && stream->frame_height) {
                video_statistics_.width = *stream->frame_width;
                video_statistics_.height = *stream->frame_height;
                video_statistics_.statistics_available |= 8;
              }
            }
#endif
            if (stream->kind.value_or("") != "audio") {
              continue;
            }
            if (streams.size() == 256) {
              streams.clear();
              break;
            }
            streams.push_back({stream->packets_received, stream->bytes_received,
                               stream->packets_lost, stream->jitter});
          }
#if defined(RTC_H264_DISPLAY)
          if (video_statistics_.inbound_streams == 0)
            video_statistics_.inbound_available = 0;
#endif
          status.statistics = SummarizeAudioStatistics(streams);
          status.statistics.sample_id = ++statistics_sequence_;
        }
      }
    } catch (...) {
      status.error = ReceiveError::kInternal;
    }
    status.video = video_status();
    return status;
  }

 private:
  template <typename T>
  bool WaitForResult(std::future<T>& result, Clock::time_point deadline) const {
    while (!options_.cancelled || !options_.cancelled->load()) {
      const auto now = Clock::now();
      if (now >= deadline)
        return false;
      if (result.wait_until(
              std::min(deadline, now + std::chrono::milliseconds(20))) ==
          std::future_status::ready)
        return !options_.cancelled || !options_.cancelled->load();
    }
    return false;
  }
  ReceiveAnswer MakeLocalDescription(bool offer, Clock::time_point deadline) {
    auto answer = webrtc::make_ref_counted<CreateAnswer>();
    auto generated = answer->result.get_future();
    if (offer) {
      peer_->CreateOffer(answer.get(), {});
    } else {
      peer_->CreateAnswer(answer.get(), {});
    }
    if (!WaitForResult(generated, deadline)) {
      return {ReceiveError::kTimeout, {}};
    }
    auto local = generated.get();
    if (!local) {
      return {ReceiveError::kSdp, {}};
    }
    auto commit = webrtc::make_ref_counted<ApplyDescription>();
    auto committed = commit->result.get_future();
    peer_->SetLocalDescription(commit.get(), local.release());
    if (!WaitForResult(committed, deadline)) {
      return {ReceiveError::kTimeout, {}};
    }
    if (!committed.get()) {
      return {ReceiveError::kSdp, {}};
    }
    // The proxy getter returns an SDK-owned pointer. Serialize on signaling
    // so ICE candidate updates cannot race use of the description object.
    auto sdp = host_->signaling()->BlockingCall([this] {
      std::string description;
      const auto* local = peer_->local_description();
      if (!local || !local->ToString(&description)) {
        description.clear();
      }
      return description;
    });
    if (sdp.empty() ||
        sdp.size() >
            (kind_ == MediaPathKind::kP2p ? kMaxPeerSdpBytes : 128 * 1024)) {
      return {ReceiveError::kSdp, {}};
    }
    return {ReceiveError::kNone, std::move(sdp)};
  }
#if defined(RTC_H264_DISPLAY)
  bool BindVideoSources(
      const webrtc::SessionDescriptionInterface& description) {
    std::vector<std::uint32_t> sources;
    for (const auto& content : description.description()->contents()) {
      if (content.rejected ||
          content.media_description()->type() != webrtc::MediaType::VIDEO) {
        continue;
      }
      for (const auto& stream : content.media_description()->streams()) {
        sources.insert(sources.end(), stream.ssrcs.begin(), stream.ssrcs.end());
      }
    }
    if (!path_ || !host_->BindVideoSources(*path_, sources)) {
      return false;
    }
#if defined(RTC_VIDEO_STARTUP_TRACE)
    for (const auto& content : description.description()->contents()) {
      if (content.rejected ||
          content.media_description()->type() != webrtc::MediaType::VIDEO) {
        continue;
      }
      for (const auto& stream : content.media_description()->streams()) {
        for (const auto source : stream.ssrcs) {
          logging::EmitVideoStage(logging::VideoStage::kRouteBound,
                                  options_.generation, 0, 0, content.mid(),
                                  source);
        }
      }
    }
#endif
    return true;
  }
  void SelectVisible(const webrtc::SessionDescriptionInterface& description,
                     const std::vector<RemoteTrack>& tracks) {
    const auto previous = selected_videos_;
    const auto widths = video_statistics_.route_widths;
    const auto heights = video_statistics_.route_heights;
    selected_videos_ = SelectVideos(description, tracks);
    selected_video_ =
        selected_videos_.empty()
            ? std::nullopt
            : std::optional<RemoteTrack>(selected_videos_.front());
    video_statistics_.route_widths = {};
    video_statistics_.route_heights = {};
    for (std::size_t i = 0; i < selected_videos_.size(); ++i) {
      for (std::size_t j = 0; j < previous.size(); ++j) {
        if (selected_videos_[i].mid == previous[j].mid &&
            selected_videos_[i].producer_id == previous[j].producer_id) {
          video_statistics_.route_widths[i] = widths[j];
          video_statistics_.route_heights[i] = heights[j];
        }
      }
    }
  }
  std::vector<RemoteTrack> SelectVideos(
      const webrtc::SessionDescriptionInterface& offer,
      const std::vector<RemoteTrack>& tracks,
      bool receive_slots = false) const {
    std::vector<RemoteTrack> selected;
    auto factory = CreateMppVideoDecoderFactory(host_->video_budget());
    for (const auto& track : tracks) {
      if (track.kind != RemoteKind::kVideo ||
          (!receive_slots && !track.active)) {
        continue;
      }
      const auto* content = offer.description()->GetContentByName(track.mid);
      if (!content || content->rejected ||
          content->media_description()->type() != webrtc::MediaType::VIDEO)
        continue;
      if (kind_ == MediaPathKind::kP2p && !receive_slots) {
        const auto direction = content->media_description()->direction();
        if (direction != webrtc::RtpTransceiverDirection::kSendOnly &&
            direction != webrtc::RtpTransceiverDirection::kSendRecv) {
          continue;  // An inactive screen must not hide a sendable camera.
        }
      }
      bool supported = false;
      for (const auto& codec : content->media_description()->codecs()) {
        if (codec.name == "H264" || codec.name == "h264")
          supported |=
              factory
                  ->QueryCodecSupport(
                      webrtc::SdpVideoFormat("H264", codec.params), false)
                  .is_supported;
      }
      if (!supported)
        continue;
      std::fprintf(
          stderr, "rtc.video.candidate source=%s direction=%u slot=%u\n",
          track.source == RemoteSource::kScreen ? "screen" : "camera",
          static_cast<unsigned>(content->media_description()->direction()),
          static_cast<unsigned>(receive_slots));
      selected.push_back(track);
    }
    if (receive_slots) {
      return selected;
    }
    selected = SelectVisibleVideos(std::move(selected));
#if defined(RTC_VIDEO_STARTUP_TRACE)
    logging::EmitVideoSelection(
        options_.generation, static_cast<std::uint32_t>(selected.size()),
        selected.size() == 2 && selected[0].uid == selected[1].uid);
#endif
    std::fprintf(stderr, "rtc.video.selection count=%zu\n", selected.size());
    return selected;
  }
  void RemoveVideoSink() {
    for (auto& binding : video_bindings_)
      host_->worker()->BlockingCall(
          [&binding] { binding.track->RemoveSink(binding.sink.get()); });
    video_bindings_.clear();
  }
  bool WaitBlank(std::uint64_t revision) { return host_->WaitBlank(revision); }
  bool BlankVideo() {
    return path_ && host_->BlankScene(*path_) == ReceiveError::kNone;
  }
#endif
  void Cleanup() noexcept {
#if defined(RTC_H264_DISPLAY)
    RemoveVideoSink();
#endif
    if (host_ && path_) {
      host_->Detach(*path_);
      path_.reset();
    } else if (peer_) {
      peer_->Close();
    }
    peer_ = nullptr;
    host_.reset();
  }

#if defined(RTC_H264_DISPLAY)
  VideoReceiveStatus video_statistics_;
  std::optional<RemoteTrack> selected_video_;
  struct VideoBinding {
    std::string mid, producer_id;
    webrtc::scoped_refptr<webrtc::VideoTrackInterface> track;
    std::unique_ptr<NativeVideoSink> sink;
  };
  std::vector<VideoBinding> video_bindings_;
  std::vector<RemoteTrack> selected_videos_;
  std::uint64_t scene_revision_ = 0;
#endif
  const ReceiverOptions options_;
  std::uint64_t statistics_sequence_ = 0;
  const MediaPathKind kind_;
  const std::shared_ptr<PeerEventQueue> peer_events_;
  enum class PeerRole { kUnset, kOfferer, kAnswerer };
  PeerRole peer_role_ = PeerRole::kUnset;
  std::string remote_sdp_;
  std::vector<RemoteTrack> peer_routes_;
  bool remote_applied_ = false;
  ReceivePeer observer_;
  std::shared_ptr<WebRtcMediaHost> host_;
  std::optional<std::uint64_t> path_;
  webrtc::scoped_refptr<webrtc::PeerConnectionInterface> peer_;
};
}  // namespace

OutputDevices ListWebRtcOutputDevices() {
  try {
    webrtc::LogMessage::LogToDebug(webrtc::LS_NONE);
    auto worker = webrtc::Thread::Create();
    if (!worker || !worker->Start()) {
      return {ReceiveError::kInternal, {}};
    }
    const auto environment = webrtc::CreateEnvironment();
    auto devices = worker->BlockingCall([&] {
      auto device = webrtc::CreateAudioDeviceModule(
          environment, webrtc::AudioDeviceModule::kLinuxAlsaAudio);
      if (!device || device->Init() != 0) {
        return OutputDevices{ReceiveError::kDevice, {}};
      }
      auto inventory = Enumerate(*device);
      device->Terminate();
      device = nullptr;
      OutputDevices result{inventory.error, {}, inventory.unavailable};
      try {
        for (auto& entry : inventory.entries) {
          result.devices.push_back(std::move(entry.device));
        }
      } catch (...) {
        return OutputDevices{ReceiveError::kInternal, {}};
      }
      return result;
    });
    worker->Stop();
    return devices;
  } catch (...) {
    return {ReceiveError::kInternal, {}};
  }
}

std::unique_ptr<AudioReceiver> MakeWebRtcReceiver(
    const ReceiverOptions& options, ReceiveError* error) {
  if (!error) {
    return nullptr;
  }
  *error = ReceiveError::kInvalidArgument;
  if (!ValidReceiverOptions(options) || options.output.identity == "default") {
    return nullptr;
  }
#if !defined(RTC_H264_DISPLAY)
  if (options.video) {
    return nullptr;
  }
#endif
  try {
    auto host = std::make_shared<WebRtcMediaHost>(options);
    auto context = std::make_unique<MediaContext>(
        [options, host](
            MediaPathKind kind,
            ReceiveError* path_error) -> std::unique_ptr<MediaPath> {
          auto path = std::make_unique<WebRtcReceiver>(options, host, kind);
          *path_error = path->Initialize();
          return *path_error == ReceiveError::kNone ? std::move(path) : nullptr;
        });
    const auto initial = context->PreparePath(MediaPathKind::kSfu);
    *error = initial.error;
    if (*error != ReceiveError::kNone) {
      return nullptr;
    }
    *error = context->SelectPath(initial.id);
    return *error == ReceiveError::kNone ? std::move(context) : nullptr;
  } catch (...) {
    *error = ReceiveError::kInternal;
    return nullptr;
  }
}

}  // namespace rtc_client::media
