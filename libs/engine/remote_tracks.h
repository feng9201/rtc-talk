// Copyright (c) 2026 rtc-rk-win contributors.
/** @file remote_tracks.h
 *  @brief Bounded, atomic parsing of the full sfu.offer consumer snapshot.
 */
#ifndef RTC_RK_CLIENT_ENGINE_REMOTE_TRACKS_H_
#define RTC_RK_CLIENT_ENGINE_REMOTE_TRACKS_H_
#include <optional>
#include <vector>
#include "rtc_client/media/remote_track.h"
#include "rtc_client/protocol/message.h"
namespace rtc_client::engine {
// Absent metadata is accepted only for legacy audio negotiation. Never infer
// video ownership from SDP ordering, stream IDs or member display names.
std::optional<std::vector<media::RemoteTrack>> ParseRemoteTracks(
    const protocol::Json& data);
}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_REMOTE_TRACKS_H_
