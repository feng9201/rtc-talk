// Copyright (c) 2026 rtc-rk-win contributors.
/** @file peer_negotiation.h
 *  @brief Bounded SDK-free SDP/ICE values; credentials never enter diagnostics.
 */
#ifndef RTC_RK_CLIENT_MEDIA_PEER_NEGOTIATION_H_
#define RTC_RK_CLIENT_MEDIA_PEER_NEGOTIATION_H_
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>
namespace rtc_client::media {
inline constexpr std::size_t kMaxPeerSdpBytes = 65536;
inline constexpr std::size_t kMaxPeerCandidateBytes = 2000;
inline constexpr std::size_t kMaxPeerCandidates = 100;
struct PeerCandidate {
  std::string candidate;
  std::string mid;
  std::int32_t mline_index =
      -1;  // -1 when omitted; an empty candidate denotes the end marker.
};
enum class PeerTransportState {
  kConnecting,
  kConnected,
  kDisconnected,
  kFailed,
  kClosed
};
enum class PeerIcePath { kUnknown, kHost, kSrflx, kRelay };
enum class PeerEventKind { kCandidate, kTransport, kSelectedPath };
struct PeerEvent {
  PeerEventKind kind = PeerEventKind::kCandidate;
  PeerCandidate candidate;
  PeerTransportState state = PeerTransportState::kConnecting;
  PeerIcePath path = PeerIcePath::kUnknown;
};
struct PeerEvents {
  std::vector<PeerEvent> events;
  bool overflow = false;  // Latched; never silently discard signaling.
};
bool ValidPeerSdp(std::string_view sdp) noexcept;
bool ValidPeerCandidate(const PeerCandidate& candidate) noexcept;
/** SDK callbacks only enqueue value copies; no receiver/control pointers.
 * Overflow is terminal for the negotiation and remains visible until teardown.
 */
class PeerEventQueue final {
 public:
  bool Push(PeerEvent event);
  PeerEvents Take();
  void Fail();

 private:
  std::mutex mutex_;
  std::vector<PeerEvent> events_;
  bool overflow_ = false;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_PEER_NEGOTIATION_H_
