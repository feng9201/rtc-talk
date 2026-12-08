// Copyright (c) 2026 rtc-rk-win contributors.
/** @file peer_negotiation.cpp
 *  @brief Wire limits match server call/room-mode.ts; bounded event delivery.
 */
#include "rtc_client/media/peer_negotiation.h"
#include <algorithm>
#include <utility>
namespace rtc_client::media {
bool ValidPeerSdp(std::string_view sdp) noexcept {
  return !sdp.empty() && sdp.size() <= kMaxPeerSdpBytes &&
         sdp.find('\0') == std::string_view::npos;
}
bool ValidPeerCandidate(const PeerCandidate& value) noexcept {
  if (value.candidate.size() > kMaxPeerCandidateBytes ||
      value.mid.size() > 32 || value.mline_index < -1 ||
      value.mline_index > 31) {
    return false;
  }
  for (const auto& text :
       {std::string_view(value.candidate), std::string_view(value.mid)}) {
    if (std::any_of(text.begin(), text.end(), [](unsigned char byte) {
          return byte < 0x20 || byte == 0x7f;
        })) {
      return false;
    }
  }
  return value.candidate.empty() ||
         (!value.mid.empty() || value.mline_index >= 0);
}
bool PeerEventQueue::Push(PeerEvent event) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (overflow_) {
    return false;
  }
  if (events_.size() >= 128 || (event.kind == PeerEventKind::kCandidate &&
                                !ValidPeerCandidate(event.candidate))) {
    overflow_ = true;
    return false;
  }
  try {
    events_.push_back(std::move(event));
    return true;
  } catch (...) {
    overflow_ = true;
    return false;
  }
}
void PeerEventQueue::Fail() {
  std::lock_guard<std::mutex> lock(mutex_);
  overflow_ = true;
}
PeerEvents PeerEventQueue::Take() {
  std::lock_guard<std::mutex> lock(mutex_);
  PeerEvents result;
  result.events.swap(events_);
  result.overflow = overflow_;
  return result;
}
}  // namespace rtc_client::media
