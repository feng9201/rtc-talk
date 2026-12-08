// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_receive.h
 *  @brief SDK-independent scene controls and selected-track presentation state.
 */
#ifndef RTC_RK_CLIENT_MEDIA_VIDEO_RECEIVE_H_
#define RTC_RK_CLIENT_MEDIA_VIDEO_RECEIVE_H_
#include <array>
#include <cstdint>
#include <optional>
#include <vector>
#include "rtc_client/media/remote_track.h"
#include "rtc_client/video/render_worker.h"
namespace rtc_client::media {
struct VideoReceiveStatus {
  RenderSnapshot renderer;
  std::optional<RemoteTrack> selected;
  std::vector<RemoteTrack> tracks;
  std::array<std::uint32_t, 2> route_widths{}, route_heights{};
  // The caller's scene revision, distinct from render-owner internal epochs.
  std::uint64_t scene_revision = 0;
  std::uint64_t requested_revision = 0, completed_revision = 0;
  std::uint32_t scene_error =
      0;  // ReceiveError numeric value, independent audio.
  std::uint64_t accepted_frames = 0, rejected_frames = 0,
                unsupported_frames = 0;
  std::uint64_t packets = 0, bytes = 0, decoded_frames = 0;
  std::uint32_t width = 0, height = 0, statistics_available = 0;
  std::uint64_t decoder_configured = 0, decoder_inputs = 0, decoder_outputs = 0,
                decoder_faults = 0;
  int decoder_code = 0, decoder_native_code = 0;
  std::uint64_t all_packets = 0, all_bytes = 0, received_frames = 0,
                pli_requests = 0;
  std::uint32_t inbound_streams = 0, inbound_available = 0;
  bool report_received = false, sink_bound = false;
  std::uint64_t decoder_created = 0;
  bool enabled = false;
};
/** Validate scene bounds/identity before admission into a worker queue.
 * Selected-route matching is checked again by the SDK adapter against its
 * latest authoritative consumer snapshot. Empty scenes explicitly hide video.
 */
bool ValidVideoScene(const RenderScene& scene) noexcept;
// Candidates have already passed transport/codec validation. At most two
// logical UID+source feeds are selected under the existing decode budget.
std::vector<RemoteTrack> SelectVisibleVideos(
    std::vector<RemoteTrack> candidates);
// Readiness of the current requested scene, not proof of physical visibility.
bool ReadyVideoScene(const VideoReceiveStatus& status,
                     std::uint64_t requested_revision) noexcept;
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_VIDEO_RECEIVE_H_
