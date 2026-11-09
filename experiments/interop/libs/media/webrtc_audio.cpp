#include "rtc_client/media/audio.h"
#include "rtc_client/logging/logger.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <future>
#include <map>
#include <thread>
#include "api/audio/audio_device.h"
#include "api/audio/audio_frame.h"
#include "api/audio/audio_frame_processor.h"
#include <mutex>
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
namespace rtc_client::media {
namespace {
using namespace std::chrono_literals;
// 编码前执行安全静音，不等待 SDP/设备操作队列。
class CaptureGate : public webrtc::AudioFrameProcessor {
 public:
  explicit CaptureGate(std::shared_ptr<MicrophoneGate> gate):gate_(std::move(gate)){}
  void Process(std::unique_ptr<webrtc::AudioFrame> frame) override {
    if(!gate_->is_open())frame->Mute();
    OnAudioFrameCallback sink;
    {std::lock_guard<std::mutex> lock(mutex_);sink=sink_;}
    if(sink)sink(std::move(frame));
  }
  void SetSink(OnAudioFrameCallback sink) override {
    std::lock_guard<std::mutex> lock(mutex_);sink_=std::move(sink);
  }
 private:
  std::shared_ptr<MicrophoneGate> gate_;std::mutex mutex_;OnAudioFrameCallback sink_;
};
class SineDevice : public webrtc::webrtc_impl::AudioDeviceModuleDefault<webrtc::AudioDeviceModule> {
 public:
  ~SineDevice() override { Terminate(); }
  int32_t RegisterAudioCallback(webrtc::AudioTransport* t) override { transport_=t;return 0; }
  int32_t StartRecording() override { recording_=true;start();return 0; }
  int32_t StartPlayout() override { playing_=true;start();return 0; }
  int32_t StopRecording() override {recording_=false;return 0;}
  int32_t StopPlayout() override {playing_=false;return 0;}
  bool Recording() const override {return recording_;}
  bool Playing() const override {return playing_;}
  int32_t Terminate() override {running_=false;if(thread_.joinable())thread_.join();return 0;}
  Json stats() const {return {{"frames",frames_.load()},{"signal_frames",signal_frames_.load()},{"rms",rms_.load()},{"clipped",clipped_.load()},{"frequency_hz",frequency_.load()}};}
 private:
  void start(){if(thread_.joinable())return;running_=true;thread_=std::thread([this]{run();});}
  void run(){
    uint64_t sample=0;auto next=std::chrono::steady_clock::now();
    int crossings=0, measured=0; int16_t previous=0;
    while(running_){
      next+=10ms;int16_t buffer[480]{};auto* t=transport_.load();
      if(t&&recording_){
        for(auto& s:buffer)s=static_cast<int16_t>(3000*std::sin(6.283185307179586*440*double(sample++)/48000));
        uint32_t level=0;t->RecordedDataIsAvailable(buffer,480,2,1,48000,0,0,0,false,level);
      }
      if(t&&playing_){
        size_t out=0;int64_t elapsed=0,ntp=0;t->NeedMorePlayData(480,2,1,48000,buffer,out,&elapsed,&ntp);
        double energy=0;out=std::min(out,size_t(480));
        for(size_t i=0;i<out;++i){
          energy+=double(buffer[i])*buffer[i];
          if(buffer[i]==INT16_MAX||buffer[i]==INT16_MIN)++clipped_;
          if(previous<=0&&buffer[i]>0)++crossings;
          previous=buffer[i];
        }
        rms_=out ? int(std::sqrt(energy/out)) : 0;
        if(rms_>100)++signal_frames_;
        ++frames_;measured+=int(out);
        if(measured>=48000){frequency_=double(crossings)*48000/measured;crossings=0;measured=0;}
      }
      std::this_thread::sleep_until(next);
    }
  }
  std::atomic<webrtc::AudioTransport*> transport_{nullptr};
  std::atomic<bool> running_{false},playing_{false},recording_{false};
  std::atomic<int> frames_{0},signal_frames_{0},rms_{0},clipped_{0};
  std::atomic<double> frequency_{0};std::thread thread_;
};
template<class T> T wait(std::future<T> future) {
  if(future.wait_for(8s)!=std::future_status::ready)throw std::runtime_error("WebRTC 操作超时");
  return future.get();
}
class CreateObserver : public webrtc::CreateSessionDescriptionObserver {
 public:
  std::promise<std::unique_ptr<webrtc::SessionDescriptionInterface>> promise;
  void OnSuccess(webrtc::SessionDescriptionInterface* d) override {promise.set_value(std::unique_ptr<webrtc::SessionDescriptionInterface>(d));}
  void OnFailure(webrtc::RTCError error) override {
    logging::emit(logging::Level::error,"media.create_description_failed",{{"code",static_cast<int>(error.type())}});
    promise.set_value(nullptr);
  }
};
class SetObserver : public webrtc::SetSessionDescriptionObserver {
 public:
  std::promise<bool> promise;
  void OnSuccess() override {promise.set_value(true);}
  void OnFailure(webrtc::RTCError error) override {
    logging::emit(logging::Level::error,"media.set_description_failed",{{"code",static_cast<int>(error.type())}});
    promise.set_value(false);
  }
};
class StatsObserver : public webrtc::RTCStatsCollectorCallback {
 public:
  std::promise<webrtc::scoped_refptr<const webrtc::RTCStatsReport>> promise;
  void OnStatsDelivered(const webrtc::scoped_refptr<const webrtc::RTCStatsReport>& r) override {promise.set_value(r);}
};
class Peer : public webrtc::PeerConnectionObserver {
 public:
  Peer(std::string name,Audio::Event event):name_(std::move(name)),event_(std::move(event)){}
  void OnSignalingChange(webrtc::PeerConnectionInterface::SignalingState) override {}
  void OnDataChannel(webrtc::scoped_refptr<webrtc::DataChannelInterface>) override {}
  void OnIceCandidate(const webrtc::IceCandidate*) override {}
  void OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState) override {}
  void OnConnectionChange(webrtc::PeerConnectionInterface::PeerConnectionState state) override {
    event_("media.state",{{"pc",name_},{"state",static_cast<int>(state)}});
  }
  void OnTrack(webrtc::scoped_refptr<webrtc::RtpTransceiverInterface> t) override {
    auto track=t->receiver()->track();
    if(track&&track->kind()=="audio")static_cast<webrtc::AudioTrackInterface*>(track.get())->GetSource()->SetVolume(gain.load());
  }
  std::atomic<double> gain{0.5};
  webrtc::scoped_refptr<webrtc::PeerConnectionInterface> pc;
 private:
  std::string name_;Audio::Event event_;
};
class WebRtcMedia : public Audio {
 public:
  WebRtcMedia(const AudioOptions& options,const Json& ice,std::shared_ptr<MicrophoneGate> gate,Event event)
      : config_({{"audio_backend",options.backend},{"recording_device",options.recording_device},
                 {"playout_device",options.playout_device},{"playout_channels",options.playout_channels}}),
        gate_(std::move(gate)),event_(std::move(event)),send_("send",event_),recv_("recv",event_),gain_(options.playout_gain) {
    const auto& config=config_;
    gate_->close();
    if(!valid_playout_gain(gain_))throw Error(400);
    if(!valid_playout_channels(options.playout_channels) ||
        (options.backend=="fake" && options.playout_channels!=1))throw Error(400);
    recv_.gain=gain_;
    // 默认不输出 WebRTC 的 SDP/候选日志，避免凭证进入诊断输出。
    webrtc::LogMessage::LogToDebug(webrtc::LS_NONE);
    try {
    network_=webrtc::Thread::CreateWithSocketServer();worker_=webrtc::Thread::Create();signaling_=webrtc::Thread::Create();
    if(!network_||!worker_||!signaling_)throw Error(503);
    network_->SetName("talk-network",nullptr);worker_->SetName("talk-worker",nullptr);signaling_->SetName("talk-signaling",nullptr);
    if(!network_->Start()||!worker_->Start()||!signaling_->Start())throw std::runtime_error("线程启动失败");
    const auto backend=config.value("audio_backend","none");
    logging::emit(logging::Level::info,"media.initializing",{{"backend",backend},{"ice_server_count",ice.size()}});
    auto env=webrtc::CreateEnvironment();
    if(backend=="fake"){
#ifdef RTC_ENABLE_TEST_AUDIO
      sine_=webrtc::make_ref_counted<SineDevice>();adm_=sine_;
#else
      throw Error(403);
#endif
    }
    else if(backend=="alsa"||backend=="pulse") {
      adm_=worker_->BlockingCall([&]{return webrtc::CreateAudioDeviceModule(env,backend=="alsa" ? webrtc::AudioDeviceModule::kLinuxAlsaAudio : webrtc::AudioDeviceModule::kLinuxPulseAudio);});
    }else throw std::runtime_error("未启用音频后端");
    if(!adm_)throw std::runtime_error("ADM 不可用");
    if(worker_->BlockingCall([&]{return adm_->Init();})!=0)throw std::runtime_error("ADM 初始化失败");
    webrtc::PeerConnectionFactoryDependencies deps;
    deps.network_thread=network_.get();deps.worker_thread=worker_.get();deps.signaling_thread=signaling_.get();deps.env=env;deps.adm=adm_;
    webrtc::AudioProcessing::Config apm;
    apm.echo_canceller.enabled=backend!="fake";
    apm.noise_suppression.enabled=backend!="fake";
    apm.gain_controller2.enabled=backend!="fake";
    apm.gain_controller1.enabled=false;
    apm.gain_controller2.input_volume_controller.enabled=false;
    apm.high_pass_filter.enabled=true;
    // 合成内容检测不经过 APM，避免默认音频选项重新启用 AEC 而抵消测试正弦。
    if(backend!="fake")deps.audio_processing_builder=std::make_unique<webrtc::BuiltinAudioProcessingBuilder>(apm);
    deps.audio_encoder_factory=webrtc::CreateAudioEncoderFactory<webrtc::AudioEncoderOpus>();
    deps.audio_decoder_factory=webrtc::CreateAudioDecoderFactory<webrtc::AudioDecoderOpus>();
    // M146 creates receive streams while applying the remote offer, BEFORE an
    // answer can reject video. A null decoder factory leaves recv_codecs empty
    // and WebRtcVideoReceiveStream dereferences front(). Use the SDK's REAL VP8
    // implementation as the engine baseline; never an empty/stub codec factory.
    // answer() stops ALL video transceivers, including VP8, before answering.
    // This is not H264/MPP support and no video capability is advertised.
    deps.video_decoder_factory=std::make_unique<
      webrtc::VideoDecoderFactoryTemplate<webrtc::LibvpxVp8DecoderTemplateAdapter>>();
    deps.audio_frame_processor=std::make_unique<CaptureGate>(gate_);
    webrtc::EnableMedia(deps);
    factory_=webrtc::CreateModularPeerConnectionFactory(std::move(deps));
    if(!factory_)throw std::runtime_error("Factory 不可用");
    rtc_config_.sdp_semantics=webrtc::SdpSemantics::kUnifiedPlan;
    for(const auto& item:ice){
      webrtc::PeerConnectionInterface::IceServer server;
      if(item.at("urls").is_array())server.urls=item.at("urls").get<std::vector<std::string>>();
      else server.urls={item.at("urls").get<std::string>()};
      server.username=item.value("username","");server.password=item.value("credential","");
      rtc_config_.servers.push_back(server);
    }
    logging::emit(logging::Level::info,"media.initialized",{{"backend",backend}});
    } catch (...) { cleanup(); throw; }
  }
  ~WebRtcMedia() override { cleanup(); }
  void cleanup() noexcept {
    gate_->close();
    logging::emit(logging::Level::info,"media.cleanup_started");
    if(send_.pc)send_.pc->Close();
    logging::emit(logging::Level::info,"media.send_closed");
    if(recv_.pc)recv_.pc->Close();
    logging::emit(logging::Level::info,"media.peers_closed");
    send_.pc=nullptr;recv_.pc=nullptr;sender_=nullptr;track_=nullptr;factory_=nullptr;
    logging::emit(logging::Level::info,"media.factory_released");
    if(adm_)worker_->BlockingCall([&]{
      adm_->StopRecording();logging::emit(logging::Level::info,"media.capture_stopped");
      adm_->StopPlayout();logging::emit(logging::Level::info,"media.playout_stopped");
      adm_->Terminate();
    });
    logging::emit(logging::Level::info,"media.adm_stopped");
    adm_=nullptr;sine_=nullptr;
    if(signaling_)signaling_->Stop();
    if(worker_)worker_->Stop();
    if(network_)network_->Stop();
    logging::emit(logging::Level::info,"media.threads_stopped");
  }
  Json offer() override {
    logging::emit(logging::Level::debug,"media.publish_offer");
    // M146 lazily initializes the voice engine on the FIRST PC and selects
    // default ADM devices there. Apply explicit selection AFTER that reset.
    create(send_);select_devices();ensure_track();
    if(!sender_){
      webrtc::RtpTransceiverInit init;init.direction=webrtc::RtpTransceiverDirection::kSendOnly;init.stream_ids={"talk"};
      auto r=send_.pc->AddTransceiver(track_,init);if(!r.ok())throw std::runtime_error("添加音轨失败");sender_=r.value()->sender();
      apply_sender(sender_,!muted_);
    }
    // 不在此重置静音：初次发布由构造默认静音，切回 SFU 时保留用户已开麦状态。
    set_local(send_,true);
    const auto transceivers=send_.pc->GetTransceivers();
    const auto mid=transceivers.front()->mid().value_or("0");
    return {{"sdp",local(send_)},{"tracks",Json::array({{{"mid",mid},{"kind","audio"},{"source","mic"}}})}};
  }
  void accept(const std::string& sdp) override {set_remote(send_,webrtc::SdpType::kAnswer,sdp);}
  Json answer(const std::string& sdp) override {
    if(sdp.size()>128*1024||sdp.find('\0')!=std::string::npos)throw Error(400);
    // Keep the complete remote offer, including every MID and BUNDLE mapping.
    // Reject video via the transceiver API, not by deleting SDP sections or
    // pretending that we can decode video. Audio remains independently usable.
    create(recv_);select_devices();set_remote(recv_,webrtc::SdpType::kOffer,sdp);
    unsigned video_rejected=0;
    for(const auto& transceiver:recv_.pc->GetTransceivers()) {
      const auto track=transceiver->receiver()->track();
      if(track && track->kind()=="video") {
        if(!transceiver->stopped() && !transceiver->stopping() && !transceiver->StopStandard().ok())
          throw Error(503);
        ++video_rejected;
      }
    }
    set_local(recv_,false);apply_gain(recv_);
    unsigned audio_receivers=0;
    for(const auto& transceiver:recv_.pc->GetTransceivers()) {
      const auto track=transceiver->receiver()->track();
      const auto direction=transceiver->current_direction();
      if(track && track->kind()=="audio" &&
          (direction==webrtc::RtpTransceiverDirection::kRecvOnly ||
           direction==webrtc::RtpTransceiverDirection::kSendRecv))++audio_receivers;
    }
    return {{"sdp",local(recv_)},{"audio_receivers",audio_receivers},{"video_rejected",video_rejected}};
  }
  void mute(bool muted) override {
    if(muted)gate_->close();
    muted_=muted;
    if(track_)track_->set_enabled(!muted);
    apply_sender(sender_,!muted);
  }
  void set_gain(double gain) override {
    if(!valid_playout_gain(gain))throw Error(400);
    gain_=gain;apply_gain(recv_);
  }
  Json devices() override {
    return worker_->BlockingCall([&]{
      Json out={{"recording",Json::array()},{"playout",Json::array()}};
      for(bool recording:{true,false}){
        const int count=recording?adm_->RecordingDevices():adm_->PlayoutDevices();
        for(int i=0;i<count;++i){
          char name[webrtc::kAdmMaxDeviceNameSize]{},guid[webrtc::kAdmMaxGuidSize]{};
          const int status=recording?adm_->RecordingDeviceName(i,name,guid):adm_->PlayoutDeviceName(i,name,guid);
          if(status==0)out[recording?"recording":"playout"].push_back({{"index",i},{"name",name},{"id",*guid?guid:name}});
        }
      }
      return out;
    });
  }
  Json stats() override {
    Json out=Json::object();
    for(auto* peer:{&send_,&recv_}){
      if(!peer->pc)continue;
      auto observer=webrtc::make_ref_counted<StatsObserver>();auto future=observer->promise.get_future();peer->pc->GetStats(observer.get());auto report=wait(std::move(future));
      uint64_t received=0,sent=0;int64_t lost=0;double jitter=0;
      for(const auto* s:report->GetStatsOfType<webrtc::RTCInboundRtpStreamStats>())if(s->kind.value_or("")=="audio"){
        received+=s->packets_received.value_or(0);lost+=s->packets_lost.value_or(0);jitter=std::max(jitter,s->jitter.value_or(0));
      }
      for(const auto* s:report->GetStatsOfType<webrtc::RTCOutboundRtpStreamStats>())if(s->kind.value_or("")=="audio")sent+=s->packets_sent.value_or(0);
      const auto key=peer==&send_?"send":"recv";
      out[key]={{"received",received},{"sent",sent},{"lost",lost},{"jitter_seconds",jitter}};

    }
    if(sine_)out["fake_playout"]=sine_->stats();
    int receiving_tracks=0;
    if(recv_.pc)for(const auto& t:recv_.pc->GetTransceivers()) {
      const auto direction=t->current_direction();
      auto track=t->receiver()->track();
      if(track && track->kind()=="audio" &&
          (direction==webrtc::RtpTransceiverDirection::kRecvOnly ||
           direction==webrtc::RtpTransceiverDirection::kSendRecv))++receiving_tracks;
    }
    out["audio_device"]=worker_->BlockingCall([&]{
      bool stereo=false;
      if(!sine_ && adm_->StereoPlayout(&stereo)!=0)throw Error(503);
      return Json{{"recording",adm_->Recording()},{"playing",adm_->Playing()},
        {"playout_channels",stereo?2:1},{"playout_gain",gain_},
        {"synthetic",bool(sine_)},{"receiving_tracks",receiving_tracks}};
    });
    return out;
  }
 private:
  void ensure_track(){
    if(track_)return;
    webrtc::AudioOptions options;
    // Linux's default AGC1 mode is adaptive ANALOG. Keep hardware gain untouched;
    // AGC2 remains digital, with its input-volume controller explicitly disabled.
    options.auto_gain_control=false;
    auto source=factory_->CreateAudioSource(options);track_=factory_->CreateAudioTrack("mic",source.get());track_->set_enabled(false);
  }
  void apply_sender(const webrtc::scoped_refptr<webrtc::RtpSenderInterface>& sender,bool enabled){
    if(!sender)return;
    auto p=sender->GetParameters();for(auto& e:p.encodings){e.active=enabled;e.max_bitrate_bps=32000;}
    if(!sender->SetParameters(p).ok()){if(track_)track_->set_enabled(false);throw std::runtime_error("设置发送状态失败");}
  }
  void apply_gain(Peer& peer){
    peer.gain=gain_;
    if(!peer.pc)return;
    for(auto& receiver:peer.pc->GetReceivers()){
      auto track=receiver->track();if(track&&track->kind()=="audio")static_cast<webrtc::AudioTrackInterface*>(track.get())->GetSource()->SetVolume(peer.gain.load());
    }
  }
  void create(Peer& peer){
    if(peer.pc)return;
    logging::emit(logging::Level::debug,"media.create_peer");
    auto r=factory_->CreatePeerConnectionOrError(rtc_config_,webrtc::PeerConnectionDependencies(&peer));
    if(!r.ok())throw std::runtime_error("创建 PC 失败");
    peer.pc=r.MoveValue();
  }
  void select_devices(){
    if(selected_)return;
    if(sine_){selected_=true;return;}
    auto list=devices();
    for(bool recording:{true,false}){
      const auto key=recording?"recording_device":"playout_device";
      const auto wanted=config_.value(key,"");if(wanted.empty())throw std::runtime_error("需要显式选择音频设备");
      int index=-1;for(const auto& d:list[recording?"recording":"playout"])if(d["id"]==wanted){index=d["index"].get<int>();break;}
      if(index<0)throw std::runtime_error("音频设备不存在");
      if(worker_->BlockingCall([&]{return recording?adm_->SetRecordingDevice(uint16_t(index)):adm_->SetPlayoutDevice(uint16_t(index));})!=0)throw std::runtime_error("设备不可用或被占用");
    }
    // The voice-engine default-device probe may have selected mono. Device
    // selection alone does not refresh that mode. Apply the approved hardware
    // channel profile AFTER selection and BEFORE any capture/playout starts.
    const bool stereo=config_.at("playout_channels").get<unsigned>()==2;
    worker_->BlockingCall([&]{
      if(stereo) {
        bool available=false;
        if(adm_->StereoPlayoutIsAvailable(&available)!=0 || !available)throw Error(503);
      }
      if(adm_->SetStereoPlayout(stereo)!=0)throw Error(503);
    });
    selected_=true;
  }
  static std::string local(Peer& p){std::string s;if(!p.pc->local_description()->ToString(&s))throw std::runtime_error("SDP 序列化失败");return s;}
  static void set_local(Peer& p,bool offer){
    logging::emit(logging::Level::debug,"media.set_local",{{"offer",offer}});
    auto c=webrtc::make_ref_counted<CreateObserver>();auto f=c->promise.get_future();
    webrtc::PeerConnectionInterface::RTCOfferAnswerOptions options;
    if(offer)p.pc->CreateOffer(c.get(),options);else p.pc->CreateAnswer(c.get(),options);
    auto description=wait(std::move(f));if(!description)throw std::runtime_error("SDP 创建失败");
    auto s=webrtc::make_ref_counted<SetObserver>();auto sf=s->promise.get_future();p.pc->SetLocalDescription(s.get(),description.release());
    if(!wait(std::move(sf)))throw std::runtime_error("设置本地 SDP 失败");
  }
  static void set_remote(Peer& p,webrtc::SdpType type,const std::string& sdp){
    if(sdp.empty()||sdp.size()>128*1024||sdp.find('\0')!=std::string::npos)throw Error(400);
    logging::emit(logging::Level::debug,"media.set_remote",{{"type",static_cast<int>(type)},{"description_bytes",sdp.size()}});
    if(!p.pc)throw std::runtime_error("PC 尚未初始化");
    auto d=webrtc::CreateSessionDescription(type,sdp);
    if(!d)throw std::runtime_error("远端 SDP 无效");
    auto s=webrtc::make_ref_counted<SetObserver>();auto f=s->promise.get_future();p.pc->SetRemoteDescription(s.get(),d.release());
    if(!wait(std::move(f)))throw std::runtime_error("设置远端 SDP 失败");
  }
  Json config_;std::shared_ptr<MicrophoneGate> gate_;Event event_;
  std::unique_ptr<webrtc::Thread> network_,worker_,signaling_;
  webrtc::scoped_refptr<webrtc::AudioDeviceModule> adm_;
  webrtc::scoped_refptr<SineDevice> sine_;
  webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> factory_;
  webrtc::PeerConnectionInterface::RTCConfiguration rtc_config_;
  Peer send_,recv_;
  webrtc::scoped_refptr<webrtc::AudioTrackInterface> track_;
  webrtc::scoped_refptr<webrtc::RtpSenderInterface> sender_;
  bool selected_=false,muted_=true;
  double gain_;
};
}
std::unique_ptr<Audio> make_webrtc_audio(const AudioOptions& options,const Json& ice,
    std::shared_ptr<MicrophoneGate> gate,Audio::Event event){
  return std::make_unique<WebRtcMedia>(options,ice,std::move(gate),std::move(event));
}
}
