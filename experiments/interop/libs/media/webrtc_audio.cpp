// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file webrtc_audio.cpp
 * @brief Real WebRTC audio adapter for the isolated interop experiment.
 */

#include "rtc_client/media/audio.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <future>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "api/audio/audio_device.h"
#include "api/audio/audio_frame.h"
#include "api/audio/audio_frame_processor.h"
#include "api/audio/audio_processing.h"
#include "api/audio/builtin_audio_processing_builder.h"
#include "api/audio/create_audio_device_module.h"
#include "api/audio_codecs/audio_decoder_factory_template.h"
#include "api/audio_codecs/audio_encoder_factory_template.h"
#include "api/audio_codecs/opus/audio_decoder_opus.h"
#include "api/audio_codecs/opus/audio_encoder_opus.h"
#include "api/audio_options.h"
#include "api/create_modular_peer_connection_factory.h"
#include "api/enable_media.h"
#include "api/environment/environment.h"
#include "api/environment/environment_factory.h"
#include "api/jsep.h"
#include "api/make_ref_counted.h"
#include "api/peer_connection_interface.h"
#include "api/rtp_transceiver_interface.h"
#include "api/stats/rtc_stats_collector_callback.h"
#include "api/stats/rtc_stats_report.h"
#include "api/stats/rtcstats_objects.h"
#include "api/video_codecs/video_decoder_factory_template.h"
#include "api/video_codecs/video_decoder_factory_template_libvpx_vp8_adapter.h"
#include "modules/audio_device/include/audio_device_default.h"
#include "rtc_base/logging.h"
#include "rtc_base/thread.h"

#include "rtc_client/logging/logger.h"

namespace rtc_client::media {
namespace {
using std::chrono_literals::operator""ms;
using std::chrono_literals::operator""s;
// 编码前执行安全静音，不等待 SDP/设备操作队列。
/** Mutes encoded capture immediately when its authorization gate closes. */
class CaptureGate : public webrtc::AudioFrameProcessor {
 public:
  explicit CaptureGate(std::shared_ptr<MicrophoneGate> gate)
      : gate_(std::move(gate)) {}
  void Process(std::unique_ptr<webrtc::AudioFrame> frame) override {
    if (!gate_->is_open()) {
      frame->Mute();
    }
    OnAudioFrameCallback sink;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      sink = sink_;
    }
    if (sink) {
      sink(std::move(frame));
    }
  }
  void SetSink(OnAudioFrameCallback sink) override {
    std::lock_guard<std::mutex> lock(mutex_);
    sink_ = std::move(sink);
  }

 private:
  std::shared_ptr<MicrophoneGate> gate_;
  std::mutex mutex_;
  OnAudioFrameCallback sink_;
};
class SineDevice : public webrtc::webrtc_impl::AudioDeviceModuleDefault<
                       webrtc::AudioDeviceModule> {
 public:
  ~SineDevice() override { Terminate(); }
  int32_t RegisterAudioCallback(webrtc::AudioTransport* t) override {
    transport_ = t;
    return 0;
  }
  int32_t StartRecording() override {
    recording_ = true;
    Start();
    return 0;
  }
  int32_t StartPlayout() override {
    playing_ = true;
    Start();
    return 0;
  }
  int32_t StopRecording() override {
    recording_ = false;
    return 0;
  }
  int32_t StopPlayout() override {
    playing_ = false;
    return 0;
  }
  bool Recording() const override { return recording_; }
  bool Playing() const override { return playing_; }
  int32_t Terminate() override {
    running_ = false;
    if (thread_.joinable()) {
      thread_.join();
    }
    return 0;
  }
  Json Stats() const {
    return {{"frames", frames_.load()},
            {"signal_frames", signal_frames_.load()},
            {"rms", rms_.load()},
            {"clipped", clipped_.load()},
            {"frequency_hz", frequency_.load()}};
  }

 private:
  void Start() {
    if (thread_.joinable()) {
      return;
    }
    running_ = true;
    thread_ = std::thread([this] { Run(); });
  }
  void Run() {
    uint64_t sample = 0;
    auto next = std::chrono::steady_clock::now();
    int crossings = 0, measured = 0;
    int16_t previous = 0;
    while (running_) {
      next += 10ms;
      int16_t buffer[480]{};
      auto* t = transport_.load();
      if (t && recording_) {
        for (auto& s : buffer) {
          s = static_cast<int16_t>(
              3000 * std::sin(6.283185307179586 * 440 *
                              static_cast<double>(sample++) / 48000));
        }
        uint32_t level = 0;
        t->RecordedDataIsAvailable(buffer, 480, 2, 1, 48000, 0, 0, 0, false,
                                   level);
      }
      if (t && playing_) {
        size_t out = 0;
        int64_t elapsed = 0, ntp = 0;
        t->NeedMorePlayData(480, 2, 1, 48000, buffer, out, &elapsed, &ntp);
        double energy = 0;
        out = std::min(out, std::size_t{480});
        for (size_t i = 0; i < out; ++i) {
          energy += static_cast<double>(buffer[i]) * buffer[i];
          if (buffer[i] == INT16_MAX || buffer[i] == INT16_MIN) {
            ++clipped_;
          }
          if (previous <= 0 && buffer[i] > 0) {
            ++crossings;
          }
          previous = buffer[i];
        }
        rms_ = out ? static_cast<int>(std::sqrt(energy / out)) : 0;
        if (rms_ > 100) {
          ++signal_frames_;
        }
        ++frames_;
        measured += static_cast<int>(out);
        if (measured >= 48000) {
          frequency_ = static_cast<double>(crossings) * 48000 / measured;
          crossings = 0;
          measured = 0;
        }
      }
      std::this_thread::sleep_until(next);
    }
  }
  std::atomic<webrtc::AudioTransport*> transport_{nullptr};
  std::atomic<bool> running_{false}, playing_{false}, recording_{false};
  std::atomic<int> frames_{0}, signal_frames_{0}, rms_{0}, clipped_{0};
  std::atomic<double> frequency_{0};
  std::thread thread_;
};
template <typename T>
std::optional<T> Wait(std::future<T> future) {
  if (future.wait_for(8s) != std::future_status::ready) {
    return std::nullopt;
  }
  return future.get();
}
/** Transfers SDK-created SDP ownership to the waiting media worker. */
class CreateObserver : public webrtc::CreateSessionDescriptionObserver {
 public:
  std::promise<std::unique_ptr<webrtc::SessionDescriptionInterface>> promise_;
  void OnSuccess(webrtc::SessionDescriptionInterface* d) override {
    promise_.set_value(std::unique_ptr<webrtc::SessionDescriptionInterface>(d));
  }
  void OnFailure(webrtc::RTCError error) override {
    logging::Emit(logging::Level::kError, "media.create_description_failed",
                  {{"code", static_cast<int>(error.type())}});
    promise_.set_value(nullptr);
  }
};
/** Reports SDK SDP application success without a business exception. */
class SetObserver : public webrtc::SetSessionDescriptionObserver {
 public:
  std::promise<bool> promise_;
  void OnSuccess() override { promise_.set_value(true); }
  void OnFailure(webrtc::RTCError error) override {
    logging::Emit(logging::Level::kError, "media.set_description_failed",
                  {{"code", static_cast<int>(error.type())}});
    promise_.set_value(false);
  }
};
/** Transfers an immutable SDK statistics report to the media worker. */
class StatsObserver : public webrtc::RTCStatsCollectorCallback {
 public:
  std::promise<webrtc::scoped_refptr<const webrtc::RTCStatsReport>> promise_;
  void OnStatsDelivered(
      const webrtc::scoped_refptr<const webrtc::RTCStatsReport>& r) override {
    promise_.set_value(r);
  }
};
/** Owns a peer observer's label, gain and connection reference. */
class Peer : public webrtc::PeerConnectionObserver {
 public:
  Peer(std::string name, Audio::Event event)
      : name_(std::move(name)), event_(std::move(event)) {}
  void OnSignalingChange(
      webrtc::PeerConnectionInterface::SignalingState) override {}
  void OnDataChannel(
      webrtc::scoped_refptr<webrtc::DataChannelInterface>) override {}
  void OnIceCandidate(const webrtc::IceCandidate*) override {}
  void OnIceGatheringChange(
      webrtc::PeerConnectionInterface::IceGatheringState) override {}
  void OnConnectionChange(
      webrtc::PeerConnectionInterface::PeerConnectionState state) override {
    if (event_) {
      event_("media.state",
             {{"pc", name_}, {"state", static_cast<int>(state)}});
    }
  }
  void OnTrack(
      webrtc::scoped_refptr<webrtc::RtpTransceiverInterface> t) override {
    auto track = t->receiver()->track();
    if (track && track->kind() == "audio") {
      static_cast<webrtc::AudioTrackInterface*>(track.get())
          ->GetSource()
          ->SetVolume(gain_.load());
    }
  }
  std::atomic<double> gain_{0.5};
  webrtc::scoped_refptr<webrtc::PeerConnectionInterface> pc_;

 private:
  std::string name_;
  Audio::Event event_;
};
/** Real SDK backend for the isolated audio diagnostic, not a product Engine. */
class WebRtcMedia final : public Audio {
 public:
  static std::unique_ptr<WebRtcMedia> Create(
      const AudioOptions& options, const Json& ice,
      std::shared_ptr<MicrophoneGate> gate, Event event) {
    if (!gate || !ValidPlayoutGain(options.playout_gain) ||
        !ValidPlayoutChannels(options.playout_channels) ||
        (options.backend == "fake" && options.playout_channels != 1)) {
      return nullptr;
    }
    gate->Close();
    std::unique_ptr<WebRtcMedia> media(
        new WebRtcMedia(options, std::move(gate), std::move(event)));
    return media->Initialize(ice) ? std::move(media) : nullptr;
  }

  ~WebRtcMedia() override { Cleanup(); }

  Result Offer() override {
    logging::Emit(logging::Level::kDebug, "media.publish_offer");
    // M146 selects default devices on the first PC. Reapply the verified
    // explicit profile AFTER that reset, before capture/playout starts.
    if (!CreatePeer(&send_) || !SelectDevices() || !EnsureTrack()) {
      return {503, Json::object()};
    }
    if (!sender_) {
      webrtc::RtpTransceiverInit init;
      init.direction = webrtc::RtpTransceiverDirection::kSendOnly;
      init.stream_ids = {"talk"};
      auto transceiver = send_.pc_->AddTransceiver(track_, init);
      if (!transceiver.ok()) {
        return {503, Json::object()};
      }
      sender_ = transceiver.value()->sender();
      if (!ApplySender(sender_, !muted_)) {
        return {503, Json::object()};
      }
    }
    // Preserve the user's authorized mute state on later SFU renegotiation.
    if (!SetLocal(&send_, true)) {
      return {503, Json::object()};
    }
    const auto transceivers = send_.pc_->GetTransceivers();
    const auto sdp = Local(send_);
    if (transceivers.empty() || !sdp) {
      return {503, Json::object()};
    }
    const std::string mid = transceivers.front()->mid().value_or("0");
    return {0,
            {{"sdp", *sdp},
             {"tracks",
              Json::array(
                  {{{"mid", mid}, {"kind", "audio"}, {"source", "mic"}}})}}};
  }

  Result Accept(const std::string& sdp) override {
    return {SetRemote(&send_, webrtc::SdpType::kAnswer, sdp), Json::object()};
  }

  Result Answer(const std::string& sdp) override {
    if (!ValidSdp(sdp)) {
      return {400, Json::object()};
    }
    if (!CreatePeer(&recv_) || !SelectDevices()) {
      return {503, Json::object()};
    }
    const int remote_status = SetRemote(&recv_, webrtc::SdpType::kOffer, sdp);
    if (remote_status != 0) {
      return {remote_status, Json::object()};
    }
    unsigned video_rejected = 0;
    // Preserve the full offer's MID/BUNDLE mapping; reject video via SDK API.
    for (const auto& transceiver : recv_.pc_->GetTransceivers()) {
      const auto track = transceiver->receiver()->track();
      if (track && track->kind() == "video") {
        if (!transceiver->stopped() && !transceiver->stopping() &&
            !transceiver->StopStandard().ok()) {
          return {503, Json::object()};
        }
        ++video_rejected;
      }
    }
    if (!SetLocal(&recv_, false)) {
      return {503, Json::object()};
    }
    ApplyGain(&recv_);
    const auto local = Local(recv_);
    if (!local) {
      return {503, Json::object()};
    }
    return {0,
            {{"sdp", *local},
             {"audio_receivers", ReceivingTracks()},
             {"video_rejected", video_rejected}}};
  }

  Result Mute(bool muted) override {
    if (muted) {
      gate_->Close();
    }
    muted_ = muted;
    if (track_) {
      track_->set_enabled(!muted);
    }
    return {ApplySender(sender_, !muted) ? 0 : 503, Json::object()};
  }

  Result SetGain(double gain) override {
    if (!ValidPlayoutGain(gain)) {
      return {400, Json::object()};
    }
    gain_ = gain;
    ApplyGain(&recv_);
    return {};
  }

  Result Devices() override {
    return {0, worker_->BlockingCall([this] {
              Json devices = {{"recording", Json::array()},
                              {"playout", Json::array()}};
              for (bool recording : {true, false}) {
                const int count = recording ? adm_->RecordingDevices()
                                            : adm_->PlayoutDevices();
                for (int index = 0; index < count; ++index) {
                  char name[webrtc::kAdmMaxDeviceNameSize]{};
                  char guid[webrtc::kAdmMaxGuidSize]{};
                  const int status =
                      recording ? adm_->RecordingDeviceName(index, name, guid)
                                : adm_->PlayoutDeviceName(index, name, guid);
                  if (status == 0) {
                    devices[recording ? "recording" : "playout"].push_back(
                        {{"index", index},
                         {"name", name},
                         {"id", *guid ? guid : name}});
                  }
                }
              }
              return devices;
            })};
  }

  Result Stats() override {
    Json stats = Json::object();
    for (Peer* peer : {&send_, &recv_}) {
      if (!peer->pc_) {
        continue;
      }
      auto observer = webrtc::make_ref_counted<StatsObserver>();
      auto future = observer->promise_.get_future();
      peer->pc_->GetStats(observer.get());
      const auto report = Wait(std::move(future));
      if (!report || !*report) {
        return {504, Json::object()};
      }
      stats[peer == &send_ ? "send" : "recv"] = PeerStats(**report);
    }
    if (sine_) {
      stats["fake_playout"] = sine_->Stats();
    }
    Result device = DeviceStats();
    if (device.code != 0) {
      return device;
    }
    stats["audio_device"] = std::move(device.data);
    return {0, std::move(stats)};
  }

 private:
  WebRtcMedia(const AudioOptions& options, std::shared_ptr<MicrophoneGate> gate,
              Event event)
      : options_(options),
        gate_(std::move(gate)),
        event_(std::move(event)),
        send_("send", event_),
        recv_("recv", event_),
        gain_(options.playout_gain) {
    recv_.gain_ = gain_;
  }

  bool Initialize(const Json& ice) {
    // Never emit SDK SDP/candidate logs containing transport credentials.
    webrtc::LogMessage::LogToDebug(webrtc::LS_NONE);
    if (!LoadIce(ice) || !CreateThreads()) {
      return false;
    }
    const webrtc::Environment environment = webrtc::CreateEnvironment();
    if (!InitializeDevice(environment)) {
      return false;
    }
    webrtc::PeerConnectionFactoryDependencies dependencies;
    dependencies.network_thread = network_.get();
    dependencies.worker_thread = worker_.get();
    dependencies.signaling_thread = signaling_.get();
    dependencies.env = environment;
    dependencies.adm = adm_;
    ConfigureMedia(&dependencies);
    factory_ =
        webrtc::CreateModularPeerConnectionFactory(std::move(dependencies));
    return factory_ != nullptr;
  }

  bool CreateThreads() {
    network_ = webrtc::Thread::CreateWithSocketServer();
    worker_ = webrtc::Thread::Create();
    signaling_ = webrtc::Thread::Create();
    if (!network_ || !worker_ || !signaling_) {
      return false;
    }
    network_->SetName("talk-network", nullptr);
    worker_->SetName("talk-worker", nullptr);
    signaling_->SetName("talk-signaling", nullptr);
    return network_->Start() && worker_->Start() && signaling_->Start();
  }

  bool InitializeDevice(const webrtc::Environment& environment) {
    if (options_.backend == "fake") {
#ifdef RTC_ENABLE_TEST_AUDIO
      sine_ = webrtc::make_ref_counted<SineDevice>();
      adm_ = sine_;
#else
      return false;
#endif
    } else if (options_.backend == "alsa" || options_.backend == "pulse") {
      adm_ = worker_->BlockingCall([this, &environment] {
        return webrtc::CreateAudioDeviceModule(
            environment, options_.backend == "alsa"
                             ? webrtc::AudioDeviceModule::kLinuxAlsaAudio
                             : webrtc::AudioDeviceModule::kLinuxPulseAudio);
      });
    } else {
      return false;
    }
    return adm_ && worker_->BlockingCall([this] { return adm_->Init(); }) == 0;
  }

  void ConfigureMedia(webrtc::PeerConnectionFactoryDependencies* dependencies) {
    const bool real_device = options_.backend != "fake";
    webrtc::AudioProcessing::Config processing;
    processing.echo_canceller.enabled = real_device;
    processing.noise_suppression.enabled = real_device;
    processing.gain_controller2.enabled = real_device;
    processing.gain_controller1.enabled = false;
    processing.gain_controller2.input_volume_controller.enabled = false;
    processing.high_pass_filter.enabled = true;
    // Synthetic content bypasses APM so AEC does not cancel the test sine.
    if (real_device) {
      dependencies->audio_processing_builder =
          std::make_unique<webrtc::BuiltinAudioProcessingBuilder>(processing);
    }
    dependencies->audio_encoder_factory =
        webrtc::CreateAudioEncoderFactory<webrtc::AudioEncoderOpus>();
    dependencies->audio_decoder_factory =
        webrtc::CreateAudioDecoderFactory<webrtc::AudioDecoderOpus>();
    // M146 constructs receive streams during SetRemoteDescription, before an
    // answer can reject video. A null decoder factory leaves recv_codecs empty
    // and crashes WebRtcVideoReceiveStream::front(). Keep the real SDK VP8
    // baseline, then reject ALL video transceivers. This is not video support.
    dependencies->video_decoder_factory =
        std::make_unique<webrtc::VideoDecoderFactoryTemplate<
            webrtc::LibvpxVp8DecoderTemplateAdapter>>();
    dependencies->audio_frame_processor = std::make_unique<CaptureGate>(gate_);
    webrtc::EnableMedia(*dependencies);
  }

  bool LoadIce(const Json& ice) {
    if (!ice.is_array()) {
      return false;
    }
    rtc_config_.sdp_semantics = webrtc::SdpSemantics::kUnifiedPlan;
    for (const Json& item : ice) {
      if (!item.is_object()) {
        return false;
      }
      const auto urls = item.find("urls");
      if (urls == item.end() || (!urls->is_string() && !urls->is_array())) {
        return false;
      }
      webrtc::PeerConnectionInterface::IceServer server;
      if (urls->is_string()) {
        server.urls = {urls->get<std::string>()};
      } else {
        for (const Json& url : *urls) {
          if (!url.is_string()) {
            return false;
          }
          server.urls.push_back(url.get<std::string>());
        }
      }
      for (const char* key : {"username", "credential"}) {
        const auto field = item.find(key);
        if (field != item.end() && !field->is_string()) {
          return false;
        }
      }
      server.username = item.value("username", "");
      server.password = item.value("credential", "");
      rtc_config_.servers.push_back(std::move(server));
    }
    return true;
  }

  void Cleanup() noexcept {
    gate_->Close();
    if (send_.pc_) {
      send_.pc_->Close();
    }
    if (recv_.pc_) {
      recv_.pc_->Close();
    }
    send_.pc_ = nullptr;
    recv_.pc_ = nullptr;
    sender_ = nullptr;
    track_ = nullptr;
    factory_ = nullptr;
    if (adm_) {
      worker_->BlockingCall([this] {
        adm_->StopRecording();
        adm_->StopPlayout();
        adm_->Terminate();
      });
    }
    adm_ = nullptr;
    sine_ = nullptr;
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

  bool EnsureTrack() {
    if (track_) {
      return true;
    }
    webrtc::AudioOptions options;
    // AGC1 must not write the analog mixer; AGC2 remains digital only.
    options.auto_gain_control = false;
    auto source = factory_->CreateAudioSource(options);
    if (!source) {
      return false;
    }
    track_ = factory_->CreateAudioTrack("mic", source.get());
    if (!track_) {
      return false;
    }
    track_->set_enabled(false);
    return true;
  }

  bool ApplySender(
      const webrtc::scoped_refptr<webrtc::RtpSenderInterface>& sender,
      bool enabled) {
    if (!sender) {
      return true;
    }
    webrtc::RtpParameters parameters = sender->GetParameters();
    for (auto& encoding : parameters.encodings) {
      encoding.active = enabled;
      encoding.max_bitrate_bps = 32000;
    }
    if (!sender->SetParameters(parameters).ok()) {
      if (track_) {
        track_->set_enabled(false);
      }
      gate_->Close();
      return false;
    }
    return true;
  }

  void ApplyGain(Peer* peer) {
    peer->gain_ = gain_;
    if (!peer->pc_) {
      return;
    }
    for (const auto& receiver : peer->pc_->GetReceivers()) {
      const auto track = receiver->track();
      if (track && track->kind() == "audio") {
        static_cast<webrtc::AudioTrackInterface*>(track.get())
            ->GetSource()
            ->SetVolume(gain_);
      }
    }
  }

  bool CreatePeer(Peer* peer) {
    if (peer->pc_) {
      return true;
    }
    auto result = factory_->CreatePeerConnectionOrError(
        rtc_config_, webrtc::PeerConnectionDependencies(peer));
    if (!result.ok()) {
      return false;
    }
    peer->pc_ = result.MoveValue();
    return true;
  }

  bool SelectDevices() {
    if (selected_) {
      return true;
    }
    if (sine_) {
      selected_ = true;
      return true;
    }
    const Result list = Devices();
    if (list.code != 0) {
      return false;
    }
    for (bool recording : {true, false}) {
      const std::string& wanted =
          recording ? options_.recording_device : options_.playout_device;
      if (wanted.empty()) {
        return false;
      }
      int index = -1;
      for (const Json& device :
           list.data[recording ? "recording" : "playout"]) {
        if (device["id"] == wanted) {
          index = device["index"].get<int>();
          break;
        }
      }
      if (index < 0 || index > std::numeric_limits<std::uint16_t>::max()) {
        return false;
      }
      if (worker_->BlockingCall([this, recording, index] {
            const auto device = static_cast<std::uint16_t>(index);
            return recording ? adm_->SetRecordingDevice(device)
                             : adm_->SetPlayoutDevice(device);
          }) != 0) {
        return false;
      }
    }
    // Keep the physically verified ES8311 stereo/48 kHz profile, after device
    // selection. Selecting the device alone does not reset the mono probe.
    selected_ = worker_->BlockingCall([this] {
      const bool stereo = options_.playout_channels == 2;
      if (stereo) {
        bool available = false;
        if (adm_->StereoPlayoutIsAvailable(&available) != 0 || !available) {
          return false;
        }
      }
      return adm_->SetStereoPlayout(stereo) == 0;
    });
    return selected_;
  }

  unsigned ReceivingTracks() const {
    unsigned count = 0;
    if (recv_.pc_) {
      for (const auto& transceiver : recv_.pc_->GetTransceivers()) {
        const auto track = transceiver->receiver()->track();
        const auto direction = transceiver->current_direction();
        if (track && track->kind() == "audio" &&
            (direction == webrtc::RtpTransceiverDirection::kRecvOnly ||
             direction == webrtc::RtpTransceiverDirection::kSendRecv)) {
          ++count;
        }
      }
    }
    return count;
  }

  Result DeviceStats() {
    const unsigned receiving = ReceivingTracks();
    return worker_->BlockingCall([this, receiving] {
      bool stereo = false;
      if (!sine_ && adm_->StereoPlayout(&stereo) != 0) {
        return Result{503, Json::object()};
      }
      return Result{0,
                    {{"recording", adm_->Recording()},
                     {"playing", adm_->Playing()},
                     {"playout_channels", stereo ? 2 : 1},
                     {"playout_gain", gain_},
                     {"synthetic", static_cast<bool>(sine_)},
                     {"receiving_tracks", receiving}}};
    });
  }

  static Json PeerStats(const webrtc::RTCStatsReport& report) {
    std::uint64_t received = 0;
    std::uint64_t sent = 0;
    std::int64_t lost = 0;
    double jitter = 0;
    for (const auto* stats :
         report.GetStatsOfType<webrtc::RTCInboundRtpStreamStats>()) {
      if (stats->kind.value_or("") == "audio") {
        received += stats->packets_received.value_or(0);
        lost += stats->packets_lost.value_or(0);
        jitter = std::max(jitter, stats->jitter.value_or(0));
      }
    }
    for (const auto* stats :
         report.GetStatsOfType<webrtc::RTCOutboundRtpStreamStats>()) {
      if (stats->kind.value_or("") == "audio") {
        sent += stats->packets_sent.value_or(0);
      }
    }
    return {{"received", received},
            {"sent", sent},
            {"lost", lost},
            {"jitter_seconds", jitter}};
  }

  static bool ValidSdp(const std::string& sdp) {
    return !sdp.empty() && sdp.size() <= 128 * 1024 &&
           sdp.find('\0') == std::string::npos;
  }

  static std::optional<std::string> Local(const Peer& peer) {
    std::string sdp;
    if (!peer.pc_ || !peer.pc_->local_description() ||
        !peer.pc_->local_description()->ToString(&sdp)) {
      return std::nullopt;
    }
    return sdp;
  }

  static bool SetLocal(Peer* peer, bool offer) {
    auto create = webrtc::make_ref_counted<CreateObserver>();
    auto future = create->promise_.get_future();
    webrtc::PeerConnectionInterface::RTCOfferAnswerOptions options;
    if (offer) {
      peer->pc_->CreateOffer(create.get(), options);
    } else {
      peer->pc_->CreateAnswer(create.get(), options);
    }
    auto description = Wait(std::move(future));
    if (!description || !*description) {
      return false;
    }
    auto observer = webrtc::make_ref_counted<SetObserver>();
    auto applied = observer->promise_.get_future();
    peer->pc_->SetLocalDescription(observer.get(), description->release());
    const auto result = Wait(std::move(applied));
    return result && *result;
  }

  static int SetRemote(Peer* peer, webrtc::SdpType type,
                       const std::string& sdp) {
    if (!ValidSdp(sdp)) {
      return 400;
    }
    if (!peer->pc_) {
      return 409;
    }
    auto description = webrtc::CreateSessionDescription(type, sdp);
    if (!description) {
      return 400;
    }
    auto observer = webrtc::make_ref_counted<SetObserver>();
    auto future = observer->promise_.get_future();
    peer->pc_->SetRemoteDescription(observer.get(), description.release());
    const auto applied = Wait(std::move(future));
    return !applied ? 504 : *applied ? 0 : 503;
  }

  const AudioOptions options_;  // Explicit immutable hardware profile.
  std::shared_ptr<MicrophoneGate>
      gate_;     // Shared with immediate safety control.
  Event event_;  // Relayed to the control executor by AudioWorker.
  std::unique_ptr<webrtc::Thread> network_, worker_, signaling_;
  webrtc::scoped_refptr<webrtc::AudioDeviceModule> adm_;
  webrtc::scoped_refptr<SineDevice>
      sine_;  // Test-only ADM, never a product input.
  webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> factory_;
  webrtc::PeerConnectionInterface::RTCConfiguration rtc_config_;
  Peer send_, recv_;  // Observer lifetime exceeds their peer connections.
  webrtc::scoped_refptr<webrtc::AudioTrackInterface> track_;
  webrtc::scoped_refptr<webrtc::RtpSenderInterface> sender_;
  bool selected_ = false;
  bool muted_ = true;
  double gain_;  // Digital gain only; no mixer operations.
};
}  // namespace

std::unique_ptr<Audio> MakeWebRtcAudio(const AudioOptions& options,
                                       const Json& ice,
                                       std::shared_ptr<MicrophoneGate> gate,
                                       Audio::Event event) {
  try {
    return WebRtcMedia::Create(options, ice, std::move(gate), std::move(event));
  } catch (...) {
    // Contain dependency/allocation exceptions at the experimental DSO
    // boundary.
    return nullptr;
  }
}
}  // namespace rtc_client::media
