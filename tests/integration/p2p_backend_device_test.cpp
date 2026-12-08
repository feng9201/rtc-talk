// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_backend_device_test.cpp
 *  @brief Real M146 SDP/ICE exchange using two paths and one qualified ADM.
 */
#include <chrono>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include "rtc_client/media/receiver.h"
#include "test.h"
namespace media = rtc_client::media;
namespace {
struct Observed {
  bool connected = false;
  media::PeerIcePath path = media::PeerIcePath::kUnknown;
  unsigned candidates = 0;
};
void Relay(media::AudioReceiver& context, std::uint64_t source,
           std::uint64_t destination, Observed& observed) {
  auto events = context.TakePathEvents(source);
  CHECK(!events.overflow);
  for (const auto& event : events.events) {
    if (event.path != media::PeerIcePath::kUnknown) {
      observed.path = event.path;
    }
    if (event.kind == media::PeerEventKind::kCandidate) {
      CHECK(context.AddCandidatePath(destination, event.candidate) ==
            media::ReceiveError::kNone);
      ++observed.candidates;
    } else if (event.kind == media::PeerEventKind::kTransport) {
      CHECK(event.state != media::PeerTransportState::kFailed);
      if (event.state == media::PeerTransportState::kConnected) {
        observed.connected = true;
      }
    }
  }
}
}  // namespace
int main(int argc, char** argv) {
  return TestMain([&] {
    CHECK(argc == 2 || (argc == 3 && std::string(argv[2]) == "--video"));
    const bool video = argc == 3;
    media::ReceiverOptions options;
    options.output.identity = argv[1];
    options.generation = 1;
    if (video)
      options.video = rtc_client::WaylandCanvas{1920, 1080, "/run/wayland-0"};
    media::ReceiveError error;
    auto context = media::MakeWebRtcReceiver(options, &error);
    CHECK(context && error == media::ReceiveError::kNone);
    CHECK(context->RetirePath(context->active_path()) ==
          media::ReceiveError::kNone);
    std::uint64_t stale = 0;
    for (int cycle = 0; cycle < 2; ++cycle) {
      const auto first = context->PreparePath(media::MediaPathKind::kP2p);
      const auto second = context->PreparePath(media::MediaPathKind::kP2p);
      CHECK(first.id != 0 && second.id != 0 && first.id != second.id);
      if (stale != 0) {
        CHECK(context->SelectPath(stale) ==
              media::ReceiveError::kInvalidArgument);
      }
      const auto offerer = cycle == 0 ? first.id : second.id;
      const auto answerer = cycle == 0 ? second.id : first.id;
      CHECK(context->AddCandidatePath(answerer, {"candidate", "0", 0}) ==
            media::ReceiveError::kInvalidArgument);
      const auto offer = context->CreateOfferPath(offerer, video);
      CHECK(offer.error == media::ReceiveError::kNone &&
            media::ValidPeerSdp(offer.sdp));
      CHECK(offer.sdp.find("a=mid:0") != std::string::npos);
      CHECK(offer.sdp.find("a=mid:1") != std::string::npos);
      CHECK(offer.sdp.find("a=mid:2") != std::string::npos);
      if (video) {
        CHECK(offer.sdp.find("H264/90000") != std::string::npos);
      }
      CHECK(context->CreateOfferPath(offerer, video).error ==
            media::ReceiveError::kInvalidArgument);
      const std::vector<media::RemoteTrack> routes{
          {"1", "", "p2p-test-camera", "peer", media::RemoteKind::kVideo,
           media::RemoteSource::kCamera},
          {"2", "", "p2p-test-screen", "peer", media::RemoteKind::kVideo,
           media::RemoteSource::kScreen}};
      const auto answer = context->AnswerPath(answerer, offer.sdp, routes);
      CHECK(answer.error == media::ReceiveError::kNone &&
            media::ValidPeerSdp(answer.sdp));
      CHECK(context->ApplyAnswerPath(offerer, answer.sdp, routes) ==
            media::ReceiveError::kNone);
      CHECK(context->ApplyAnswerPath(offerer, answer.sdp, routes) ==
            media::ReceiveError::kInvalidArgument);
      Observed first_state, second_state;
      const auto deadline =
          std::chrono::steady_clock::now() + std::chrono::seconds(10);
      while (std::chrono::steady_clock::now() < deadline) {
        Relay(*context, first.id, second.id, first_state);
        Relay(*context, second.id, first.id, second_state);
        if (first_state.connected && second_state.connected &&
            first_state.path != media::PeerIcePath::kUnknown &&
            second_state.path != media::PeerIcePath::kUnknown)
          break;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
      }
      CHECK(first_state.connected && second_state.connected);
      CHECK(first_state.path != media::PeerIcePath::kUnknown &&
            second_state.path != media::PeerIcePath::kUnknown);
      CHECK(first_state.candidates > 0 && second_state.candidates > 0);
      CHECK(context->SelectPath(offerer) == media::ReceiveError::kNone);
      const auto status = context->snapshot();
      CHECK(status.connected && !status.recording);
      CHECK(!status.video.selected);  // Neither recvonly endpoint sends video.
      CHECK(context->SelectPath(answerer) == media::ReceiveError::kNone);
      CHECK(context->snapshot().connected);
      CHECK(context->RetirePath(first.id) == media::ReceiveError::kNone);
      CHECK(context->RetirePath(second.id) == media::ReceiveError::kNone);
      stale = first.id;
      std::cout << "cycle=" << cycle << " offer_answer=1 ice_connected=2 path="
                << static_cast<int>(first_state.path) << " candidates="
                << first_state.candidates + second_state.candidates
                << " video_sdp=" << video << " capture=0 closed_paths=2\n"
                << std::flush;
    }
    context.reset();
  });
}
