// Copyright (c) 2026 rtc-rk-win contributors.
/** @file p2p_backend_fixture.h
 *  @brief Test-only typed media backend for room/owner coordination tests.
 */
#ifndef RTC_RK_CLIENT_TESTS_UNIT_P2P_BACKEND_FIXTURE_H_
#define RTC_RK_CLIENT_TESTS_UNIT_P2P_BACKEND_FIXTURE_H_
#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "rtc_client/media/receiver.h"
#include "test.h"
namespace p2p_fixture {
namespace media = rtc_client::media;
struct State {
  std::atomic<int> alive{0}, candidates{0}, retired{0}, updates{0}, blanks{0};
  bool fail_answer = false, overflow = false, video = false;
  std::vector<media::RemoteTrack> routes;
};
class Backend final : public media::AudioReceiver {
 public:
  explicit Backend(std::shared_ptr<State> state) : state_(std::move(state)) {
    ++state_->alive;
  }
  ~Backend() override { --state_->alive; }
  std::uint64_t active_path() const override { return active_; }
  media::PreparedPath PreparePath(media::MediaPathKind kind) override {
    CHECK(kind == media::MediaPathKind::kP2p);
    return {media::ReceiveError::kNone, 2};
  }
  media::ReceiveAnswer CreateOfferPath(std::uint64_t path,
                                       bool video) override {
    CHECK(path == 2);
    state_->video = video;
    return {media::ReceiveError::kNone, "local-offer"};
  }
  media::ReceiveAnswer AnswerPath(
      std::uint64_t path, const std::string& offer,
      const std::vector<media::RemoteTrack>& routes) override {
    CHECK(path == 2 && offer == "remote-offer");
    state_->routes = routes;
    remote_ = true;
    return state_->fail_answer
               ? media::ReceiveAnswer{media::ReceiveError::kSdp, {}}
               : media::ReceiveAnswer{media::ReceiveError::kNone,
                                      "local-answer"};
  }
  media::ReceiveError ApplyAnswerPath(
      std::uint64_t path, const std::string& answer,
      const std::vector<media::RemoteTrack>& routes) override {
    CHECK(path == 2 && answer == "remote-answer");
    state_->routes = routes;
    remote_ = true;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError UpdateTracksPath(
      std::uint64_t path,
      const std::vector<media::RemoteTrack>& routes) override {
    CHECK(path == 2 && remote_ && scene_revision_ == 0);
    state_->routes = routes;
    ++state_->updates;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError AddCandidatePath(std::uint64_t path,
                                       const media::PeerCandidate&) override {
    CHECK(path == 2 && remote_);
    ++state_->candidates;
    return media::ReceiveError::kNone;
  }
  media::PeerEvents TakePathEvents(std::uint64_t path) override {
    CHECK(path == 2);
    if (state_->overflow) {
      return {{}, true};
    }
    media::PeerEvents result;
    if (!gathered_) {
      gathered_ = true;
      media::PeerEvent event;
      event.candidate = {"local-candidate", "0", 0};
      result.events.push_back(event);
      result.events.push_back(
          {});  // End marker must omit negative index on wire.
    }
    if (remote_ && !connected_) {
      connected_ = true;
      media::PeerEvent event;
      event.kind = media::PeerEventKind::kTransport;
      event.state = media::PeerTransportState::kConnected;
      result.events.push_back(event);  // Deliberately connected before path.
      event.kind = media::PeerEventKind::kSelectedPath;
      event.path = media::PeerIcePath::kHost;
      result.events.push_back(event);
    }
    return result;
  }
  media::ReceiveError SelectPath(std::uint64_t path) override {
    CHECK(path == 2 && connected_);
    active_ = path;
    return media::ReceiveError::kNone;
  }
  media::ReceiveError RetirePath(std::uint64_t path) override {
    CHECK(path == 1 && active_ == 2);
    ++state_->retired;
    return media::ReceiveError::kNone;
  }
  media::ReceiveAnswer Answer(const std::string&) override { return {}; }
  media::ReceiveError SetOutputGain(double) override {
    return media::ReceiveError::kNone;
  }
  media::ReceiveError SetVideoScene(
      const rtc_client::RenderScene& scene) override {
    CHECK(active_ == 2);
    scene_revision_ = scene.views.empty() ? 0 : scene.revision;
    if (scene.views.empty()) {
      ++state_->blanks;
    }
    return media::ReceiveError::kNone;
  }
  media::VideoReceiveStatus video_status() override {
    media::VideoReceiveStatus video;
    video.enabled = state_->video;
    video.scene_revision = scene_revision_;
    if (active_ == 2) {
      for (const auto& route : state_->routes) {
        if (route.active) {
          video.tracks.push_back(route);
        }
      }
      if (!video.tracks.empty()) {
        video.selected = video.tracks.front();
      }
    }
    return video;
  }
  media::ReceiveSnapshot snapshot() override {
    media::ReceiveSnapshot status;
    status.connected = connected_ && active_ == 2;
    status.configured_channels = 2;
    status.video = video_status();
    return status;
  }

 private:
  std::shared_ptr<State> state_;
  std::uint64_t active_ = 1, scene_revision_ = 0;
  bool remote_ = false, gathered_ = false, connected_ = false;
};
}  // namespace p2p_fixture
#endif  // RTC_RK_CLIENT_TESTS_UNIT_P2P_BACKEND_FIXTURE_H_
