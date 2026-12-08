// Copyright (c) 2026 rtc-rk-win contributors.
/** @file remote_track.h
 *  @brief Authoritative SFU identities, independent of SDK and UI types.
 */
#ifndef RTC_RK_CLIENT_MEDIA_REMOTE_TRACK_H_
#define RTC_RK_CLIENT_MEDIA_REMOTE_TRACK_H_
#include <string>
namespace rtc_client::media {
enum class RemoteKind { kAudio, kVideo };
enum class RemoteSource { kMicrophone, kCamera, kScreen };
struct RemoteTrack {
  std::string mid;
  std::string consumer_id;
  std::string producer_id;
  std::string uid;
  RemoteKind kind = RemoteKind::kAudio;
  RemoteSource source = RemoteSource::kMicrophone;
  // Visibility is separate from a pre-negotiated P2P receive slot.
  bool active = true;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_REMOTE_TRACK_H_
