// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receiver_device_test.cpp
 *  @brief Explicit real output initialization and OpenSSL/BoringSSL
 * coexistence.
 */
#include "rtc_client/media/receiver.h"

#include <openssl/ssl.h>

#include <iostream>
#include <memory>
#include <string>

#include "test.h"

namespace {
// Public, inert negotiation fixture: no remote socket, media source or camera.
// Transport values are test constants and are never used as real credentials.
const char kMixedOffer[] =
    "v=0\r\no=- 100 1 IN IP4 127.0.0.1\r\ns=-\r\nt=0 0\r\n"
    "a=group:BUNDLE 0 video\r\na=ice-lite\r\na=msid-semantic: WMS remote\r\n"
    "m=audio 9 UDP/TLS/RTP/SAVPF 111\r\nc=IN IP4 0.0.0.0\r\n"
    "a=mid:0\r\na=ice-ufrag:fixture\r\na=ice-pwd:fixturePassword0123456789\r\n"
    "a=fingerprint:sha-256 00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F:"
    "10:11:12:13:14:15:16:17:18:19:1A:1B:1C:1D:1E:1F\r\n"
    "a=setup:actpass\r\na=rtcp-mux\r\na=sendonly\r\n"
    "a=rtpmap:111 opus/48000/2\r\na=fmtp:111 minptime=10;useinbandfec=1\r\n"
    "a=msid:remote microphone\r\na=ssrc:12345 cname:fixture\r\n"
    "m=video 9 UDP/TLS/RTP/SAVPF 120\r\nc=IN IP4 0.0.0.0\r\na=mid:video\r\n"
    "a=ice-ufrag:fixture\r\na=ice-pwd:fixturePassword0123456789\r\n"
    "a=fingerprint:sha-256 00:01:02:03:04:05:06:07:08:09:0A:0B:0C:0D:0E:0F:"
    "10:11:12:13:14:15:16:17:18:19:1A:1B:1C:1D:1E:1F\r\n"
    "a=setup:actpass\r\na=rtcp-mux\r\na=sendonly\r\n"
    "a=rtpmap:120 H264/90000\r\n"
    "a=fmtp:120 packetization-mode=1;profile-level-id=42e01f;"
    "level-asymmetry-allowed=1\r\na=msid:remote screen\r\n"
    "a=ssrc:12346 cname:fixture\r\n";

std::string Section(const std::string& sdp, const std::string& kind) {
  const auto start = sdp.find("m=" + kind + " ");
  CHECK(start != std::string::npos);
  const auto end = sdp.find("\r\nm=", start);
  return sdp.substr(start, end == std::string::npos ? end : end - start);
}
}  // namespace

int main(int argc, char** argv) {
  return TestMain([&] {
    auto tls = std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)>(
        SSL_CTX_new(TLS_client_method()), SSL_CTX_free);
    CHECK(tls);
    const auto devices = rtc_client::media::ListWebRtcOutputDevices();
    std::cout << "enumeration_error=" << static_cast<int>(devices.error)
              << " skipped=" << devices.unavailable_entries << '\n'
              << std::flush;
    CHECK(devices.error == rtc_client::media::ReceiveError::kNone);
    for (const auto& device : devices.devices) {
      std::cout << "output=" << device.identity << '\n';
    }
    if (argc == 1) {
      return;
    }
    CHECK(argc == 2 || (argc == 3 && std::string(argv[2]) == "--negotiate"));
    rtc_client::media::ReceiverOptions options;
    options.output.identity = argv[1];
    rtc_client::media::ReceiveError error;
    auto receiver = rtc_client::media::MakeWebRtcReceiver(options, &error);
    std::cout << "receiver_error=" << static_cast<int>(error) << '\n'
              << std::flush;
    CHECK(receiver && error == rtc_client::media::ReceiveError::kNone);
    const auto status = receiver->snapshot();
    CHECK(status.error == rtc_client::media::ReceiveError::kNone);
    CHECK(!status.recording && !status.playing && status.audio_tracks == 0);
    CHECK(status.configured_channels == 2);
    CHECK(receiver->Answer("not an SDP").error ==
          rtc_client::media::ReceiveError::kSdp);
    CHECK(receiver->Answer("").error ==
          rtc_client::media::ReceiveError::kInvalidArgument);
    CHECK(!receiver->snapshot().recording);
    const auto p2p =
        receiver->PreparePath(rtc_client::media::MediaPathKind::kP2p);
    CHECK(p2p.id != 0 && p2p.error == rtc_client::media::ReceiveError::kNone);
    CHECK(receiver->RetirePath(p2p.id) ==
          rtc_client::media::ReceiveError::kNone);
    const auto standby =
        receiver->PreparePath(rtc_client::media::MediaPathKind::kSfu);
    CHECK(standby.id != 0 &&
          standby.error == rtc_client::media::ReceiveError::kNone);
    CHECK(receiver->PreparePath(rtc_client::media::MediaPathKind::kSfu).id ==
          0);
    CHECK(receiver->AnswerPath(standby.id, "not an SDP", {}).error ==
          rtc_client::media::ReceiveError::kSdp);
    CHECK(receiver->SelectPath(standby.id) ==
          rtc_client::media::ReceiveError::kNone);
    CHECK(receiver->RetirePath(1) == rtc_client::media::ReceiveError::kNone);
    CHECK(receiver->SelectPath(1) ==
          rtc_client::media::ReceiveError::kInvalidArgument);
    CHECK(!receiver->snapshot().recording && !receiver->snapshot().playing);
    std::cout << "context: shared_sfu_paths=2 standby_select=1 "
                 "stale_id_rejected=1 p2p_backend_prepared=1\n";
    if (argc == 3) {
      const auto answer = receiver->Answer(kMixedOffer);
      std::cout << "answer_error=" << static_cast<int>(answer.error) << '\n'
                << std::flush;
      CHECK(answer.error == rtc_client::media::ReceiveError::kNone);
      const auto audio = Section(answer.sdp, "audio");
      const auto video = Section(answer.sdp, "video");
      CHECK(audio.rfind("m=audio 0 ", 0) != 0);
      CHECK(audio.find("a=recvonly") != std::string::npos);
      CHECK(audio.find("a=mid:0") != std::string::npos);
      CHECK(video.rfind("m=video 0 ", 0) == 0);
      CHECK(video.find("a=mid:video") != std::string::npos);
      const auto negotiated = receiver->snapshot();
      CHECK(negotiated.audio_tracks == 1 && !negotiated.recording);
      CHECK(negotiated.error == rtc_client::media::ReceiveError::kNone);
      CHECK(negotiated.configured_channels == 2);
      std::cout << "mixed_offer: audio_recvonly=1 video_rejected=1 channels=2 "
                   "recording=0\n";
    }
    receiver.reset();  // Waits for real SDK threads and device release.
    CHECK(SSL_CTX_get_verify_mode(tls.get()) == SSL_VERIFY_NONE);
    std::cout << "SDK resources released, no capture\n";
  });
}
