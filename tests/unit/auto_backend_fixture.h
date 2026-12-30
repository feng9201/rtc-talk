// Copyright (c) 2026 rtc-rk-win contributors.
/** @file auto_backend_fixture.h
 *  @brief Test-only paths with independent readiness and display ownership.
 */
#ifndef RTC_RK_CLIENT_TESTS_UNIT_AUTO_BACKEND_FIXTURE_H_
#define RTC_RK_CLIENT_TESTS_UNIT_AUTO_BACKEND_FIXTURE_H_
#include <atomic>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "rtc_client/media/media_context.h"
#include "test.h"
namespace auto_fixture {
namespace media = rtc_client::media;
struct State {
  std::atomic<bool> network_failure{false};
  int next = 0, owner = 0, audible = 0, pools = 0;
  bool paused = false, fail_answer = false, scene = false;
  std::atomic<int> retired{0}, live{0}, pauses{0};
  std::atomic<int> cameras{0}, screens{0}, updates{0};
};
class Path final : public media::MediaPath {
 public:
  Path(std::shared_ptr<State> state, media::MediaPathKind kind)
      : state_(std::move(state)), kind_(kind), id_(++state_->next) {
    ++state_->live;
  }
  ~Path() override { --state_->live; }
  media::ReceiveError Activate() override {
    CHECK(state_->owner == 0 || state_->owner == id_);
    state_->owner = state_->audible = id_;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError Deactivate() override {
    CHECK(!state_->scene);
    if (state_->owner == id_) {
      state_->owner = state_->audible = 0;
    }
    return media::ReceiveError::kNone;
  }
  media::ReceiveError SuspendVideo(bool pause) override {
    state_->paused = pause;
    state_->pools = pause ? 0 : 2;
    ++state_->pauses;
    return media::ReceiveError::kNone;
  }
  media::ReceiveAnswer Answer(const std::string& offer) override {
    CHECK(state_->paused || kind_ == media::MediaPathKind::kSfu);
    if (state_->fail_answer) {
      return {media::ReceiveError::kSdp, {}};
    }
    remote_ = true;
    return {media::ReceiveError::kNone,
            offer == "sfu-offer" ? "sfu-answer" : "local-answer"};
  }
  media::ReceiveAnswer AnswerWithTracks(
      const std::string& offer,
      const std::vector<media::RemoteTrack>& tracks) override {
    auto result = Answer(offer);
    if (result.error == media::ReceiveError::kNone) {
      RecordTracks(tracks);
    }
    return result;
  }
  media::ReceiveError UpdatePeerTracks(
      const std::vector<media::RemoteTrack>& tracks) override {
    CHECK(remote_);
    if (kind_ == media::MediaPathKind::kSfu) {
      CHECK(!state_->paused);
    }
    RecordTracks(tracks);
    ++state_->updates;
    return media::ReceiveError::kNone;
  }
  media::ReceiveAnswer CreatePeerOffer(bool) override {
    CHECK(state_->paused && kind_ == media::MediaPathKind::kP2p);
    return {media::ReceiveError::kNone, "local-offer"};
  }
  media::ReceiveError ApplyPeerAnswer(
      const std::string&, const std::vector<media::RemoteTrack>&) override {
    CHECK(state_->paused);
    remote_ = true;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError AddPeerCandidate(const media::PeerCandidate&) override {
    CHECK(remote_);
    return media::ReceiveError::kNone;
  }
  media::PeerEvents TakePeerEvents() override {
    if (!remote_ || connected_) {
      return {};
    }
    connected_ = true;
    media::PeerEvent event;
    event.kind = media::PeerEventKind::kTransport;
    event.state = media::PeerTransportState::kConnected;
    event.path = media::PeerIcePath::kHost;
    return {{event}, false};
  }
  media::ReceiveSnapshot snapshot() override {
    media::ReceiveSnapshot result;
    result.connected = remote_ && !state_->network_failure;
    if (state_->network_failure)
      result.error = media::ReceiveError::kNetwork;
    result.playing = state_->audible == id_;
    result.video.enabled = true;
    return result;
  }
  media::ReceiveError SetOutputGain(double) override {
    return media::ReceiveError::kNone;
  }

 private:
  void RecordTracks(const std::vector<media::RemoteTrack>& tracks) {
    state_->cameras = 0;
    state_->screens = 0;
    for (const auto& track : tracks) {
      if (track.active && track.source == media::RemoteSource::kCamera) {
        ++state_->cameras;
      }
      if (track.active && track.source == media::RemoteSource::kScreen) {
        ++state_->screens;
      }
    }
  }
  std::shared_ptr<State> state_;
  media::MediaPathKind kind_;
  int id_;
  bool remote_ = false, connected_ = false;
};
}  // namespace auto_fixture
#endif  // RTC_RK_CLIENT_TESTS_UNIT_AUTO_BACKEND_FIXTURE_H_
