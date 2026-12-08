// Copyright (c) 2026 rtc-rk-win contributors.
/** @file media_host_device_test.cpp
 *  @brief Real SDK shared-host ownership test; no SDP, playback or capture.
 */
#include <atomic>
#include <iostream>
#include <memory>
#include <string>
#include "webrtc_media_host.h"
#include "test.h"
namespace media = rtc_client::media;
namespace {
class PeerObserver final : public webrtc::PeerConnectionObserver {
 public:
  void OnSignalingChange(
      webrtc::PeerConnectionInterface::SignalingState) override {}
  void OnDataChannel(
      webrtc::scoped_refptr<webrtc::DataChannelInterface>) override {}
  void OnIceCandidate(const webrtc::IceCandidate*) override {}
  void OnIceGatheringChange(
      webrtc::PeerConnectionInterface::IceGatheringState) override {}
};
webrtc::scoped_refptr<webrtc::PeerConnectionInterface> CreatePeer(
    media::WebRtcMediaHost& host, PeerObserver& observer) {
  webrtc::PeerConnectionInterface::RTCConfiguration config;
  config.sdp_semantics = webrtc::SdpSemantics::kUnifiedPlan;
  auto created = host.factory()->CreatePeerConnectionOrError(
      config, webrtc::PeerConnectionDependencies(&observer));
  CHECK(created.ok());
  return created.MoveValue();
}
}  // namespace
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 2);
    media::ReceiverOptions options;
    options.output.identity = argv[1];
    for (int cycle = 0; cycle < 3; ++cycle) {
      // Callback and observer owners outlive host teardown even if CHECK
      // throws.
      PeerObserver first_observer, second_observer, rejected_observer;
      std::atomic<double> first_gain{-1}, second_gain{-1};
      auto host = std::make_shared<media::WebRtcMediaHost>(options);
      CHECK(host->Initialize() == media::ReceiveError::kNone);
      const auto* factory = host->factory();
      const auto* device = host->device();
      CHECK(host->Initialize() == media::ReceiveError::kNone);
      CHECK(host->factory() == factory && host->device() == device);
      auto first = CreatePeer(*host, first_observer);
      auto second = CreatePeer(*host, second_observer);
      const auto first_path =
          host->Attach(first, [&](double gain) { first_gain.store(gain); });
      const auto second_path =
          host->Attach(second, [&](double gain) { second_gain.store(gain); });
      CHECK(first_path && second_path);
      CHECK(first_gain.load() == 0 && second_gain.load() == 0);
      auto rejected = CreatePeer(*host, rejected_observer);
      CHECK(!host->Attach(rejected, [](double) {}));
      rejected->Close();
      rejected = nullptr;
      CHECK(host->ClaimScene(*first_path));
      CHECK(!host->ClaimScene(*second_path));
      const auto first_revision = host->NextSceneRevision(*first_path);
      CHECK(first_revision && !host->NextSceneRevision(*second_path));
      CHECK(host->ReleaseScene(*first_path) == media::ReceiveError::kNone);
      CHECK(host->ClaimScene(*second_path));
      const auto next_revision = host->NextSceneRevision(*second_path);
      CHECK(next_revision && *next_revision > *first_revision);
      CHECK(!host->NextSceneRevision(*first_path));
      CHECK(host->Select(*first_path));
      CHECK(host->SetOutputGain(0.4) == media::ReceiveError::kNone);
      CHECK(first_gain.load() == 0.4 && second_gain.load() == 0);
      CHECK(host->Select(*second_path));
      CHECK(first_gain.load() == 0 && second_gain.load() == 0.4);
      host->Detach(*first_path);
      first = nullptr;
      CHECK(!host->Select(*first_path));
      CHECK(host->OwnsScene(*second_path));
      CHECK(!host->ClaimScene(*first_path));
      CHECK(host->SetOutputGain(0) == media::ReceiveError::kNone);
      CHECK(second_gain.load() == 0);
      CHECK(host->SetOutputGain(0.25) == media::ReceiveError::kNone);
      CHECK(second_gain.load() == 0.25);
      host->worker()->BlockingCall([&] {
        CHECK(!host->device()->Playing() && !host->device()->Recording());
      });
      host->Detach(*second_path);
      second = nullptr;
      host.reset();
      std::cout << "cycle=" << cycle
                << " peers=2 shared_factory=1 shared_adm=1 "
                   "gate_handover=1 scene_owner=1 scene_revision=1 "
                   "stale_path_rejected=1 closed=1\n"
                << std::flush;
    }
  });
}
