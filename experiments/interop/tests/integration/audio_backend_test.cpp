// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file audio_backend_test.cpp
 * @brief Regression tests for audio backend behavior.
 */

#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "rtc_client/media/audio.h"
#include "test.h"
#ifdef RTC_TEST_WITH_TLS
#include <asio/ssl.hpp>
#endif
using rtc_client::MicrophoneGate;
using rtc_client::media::Audio;
using rtc_client::media::AudioOptions;
using rtc_client::media::Json;
using rtc_client::media::MakeWebRtcAudio;
using rtc_client::media::Result;

namespace {
Json ResultData(Result result) {
  CHECK(result.code == 0);
  return std::move(result.data);
}

struct Section {
  std::string kind, mid;
  unsigned port;
};
std::vector<Section> Sections(const std::string& sdp) {
  std::vector<Section> result;
  std::istringstream lines(sdp);
  std::string line;
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.rfind("m=", 0) == 0) {
      Section section;
      std::istringstream values(line.substr(2));
      values >> section.kind >> section.port;
      CHECK(!values.fail());
      result.push_back(std::move(section));
    } else if (line.rfind("a=mid:", 0) == 0 && !result.empty()) {
      result.back().mid = line.substr(6);
    }
  }
  return result;
}
// A valid mixed offer derived from the live SDK's real audio offer. Transport
// credentials stay in memory; this fixture never logs SDP or opens a camera.
std::string MixedOffer(const std::string& audio, unsigned videos,
                       bool paused = false) {
  std::string transport, line;
  std::istringstream lines(audio);
  while (std::getline(lines, line)) {
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    if (line.rfind("a=ice-", 0) == 0 || line.rfind("a=fingerprint:", 0) == 0 ||
        line.rfind("a=setup:", 0) == 0) {
      transport += line + "\r\n";
    }
  }
  CHECK(!transport.empty());
  auto result = audio;
  const auto group = result.find("a=group:BUNDLE ");
  CHECK(group != std::string::npos);
  auto end = result.find("\r\n", group);
  CHECK(end != std::string::npos);
  for (unsigned i = 0; i < videos; ++i) {
    const auto mid = "video" + std::to_string(i);
    result.insert(end, " " + mid);
    end += mid.size() + 1;
    result +=
        "m=video 9 UDP/TLS/RTP/SAVPF 120\r\nc=IN IP4 0.0.0.0\r\na=mid:" + mid +
        "\r\n" + transport +
        "a=rtcp-mux\r\na=" + (paused ? "inactive" : "sendonly") +
        "\r\na=rtpmap:120 H264/90000\r\na=fmtp:120 "
        "packetization-mode=1;profile-level-id=42e01f;level-asymmetry-allowed="
        "1\r\n" +
        "a=msid:remote screen" + std::to_string(i) +
        "\r\na=ssrc:" + std::to_string(90001 + i) + " cname:remote\r\n";
  }
  return result;
}
void CheckMixed(Audio& audio, const std::string& offer, unsigned videos) {
  const auto answer = ResultData(audio.Answer(offer));
  const auto parsed = Sections(answer.at("sdp").get<std::string>());
  CHECK(parsed.size() == videos + 1);
  CHECK(parsed[0].kind == "audio");
  CHECK(parsed[0].port != 0);
  for (unsigned i = 0; i < videos; ++i) {
    CHECK(parsed[i + 1].kind == "video");
    CHECK(parsed[i + 1].port == 0);
    CHECK(parsed[i + 1].mid == "video" + std::to_string(i));
  }
  CHECK(answer.at("audio_receivers") == 1);
  CHECK(answer.at("video_rejected") == videos);
}
}  // namespace
int main() {
  return TestMain([] {
#ifdef RTC_TEST_WITH_TLS
    asio::ssl::context context(asio::ssl::context::tls_client);
    context.set_verify_mode(asio::ssl::verify_peer);
    CHECK(context.native_handle() != nullptr);
#endif
    auto gate = std::make_shared<MicrophoneGate>();
    AudioOptions options;
    options.backend = "fake";
    auto audio =
        MakeWebRtcAudio(options, Json::array(), gate, [](std::string, Json) {});
    CHECK(audio);
    CHECK(
        ResultData(audio->Stats()).at("audio_device").at("playout_channels") ==
        1);
    CHECK(!gate->is_open());
    const auto offer = ResultData(audio->Offer());
    CHECK(offer.at("tracks").size() == 1);
    CHECK(offer.at("tracks")[0].at("kind") == "audio");
    const auto sdp = offer.at("sdp").get<std::string>();
    CHECK(sdp.find("opus/48000") != std::string::npos);
    CHECK(sdp.find("m=video ") == std::string::npos);
    CHECK(!gate->is_open());
    const auto ticket = gate->BeginOpenRequest();
    CHECK(gate->OpenIfCurrent(ticket));
    CHECK(audio->Mute(true).code == 0);
    CHECK(!gate->is_open());
    CHECK(!gate->OpenIfCurrent(ticket));
    CheckMixed(*audio, MixedOffer(sdp, 1), 1);
    CheckMixed(*audio, MixedOffer(sdp, 1), 1);
    CheckMixed(*audio, MixedOffer(sdp, 2), 2);
    CheckMixed(*audio, MixedOffer(sdp, 2, true), 2);
    CheckMixed(*audio, MixedOffer(sdp, 2), 2);
    CHECK(!gate->is_open());
    CHECK(ResultData(audio->Stats()).contains("send"));
    CHECK(audio->SetGain(0.0).code == 0);
    CHECK(ResultData(audio->Stats()).at("audio_device").at("playout_gain") ==
          0.0);
    CHECK(audio->SetGain(0.03).code == 0);
    CHECK(ResultData(audio->Stats()).at("audio_device").at("playout_gain") ==
          0.03);
    for (const double value :
         {-0.1, 1.1, std::numeric_limits<double>::infinity(),
          std::numeric_limits<double>::quiet_NaN()}) {
      CHECK(audio->SetGain(value).code == 400);
      CHECK(ResultData(audio->Stats()).at("audio_device").at("playout_gain") ==
            0.03);
    }
    audio.reset();
    CHECK(!gate->is_open());
  });
}
