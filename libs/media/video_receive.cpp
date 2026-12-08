// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_receive.cpp
 *  @brief Bound untrusted scene controls before entering media/SDK queues.
 */
#include "rtc_client/media/video_receive.h"
#include <algorithm>
namespace rtc_client::media {
std::vector<RemoteTrack> SelectVisibleVideos(
    std::vector<RemoteTrack> candidates) {
  candidates.erase(
      std::remove_if(candidates.begin(), candidates.end(),
                     [](const auto& track) {
                       return !track.active ||
                              track.kind != RemoteKind::kVideo ||
                              (track.source != RemoteSource::kCamera &&
                               track.source != RemoteSource::kScreen);
                     }),
      candidates.end());
  std::stable_sort(candidates.begin(), candidates.end(),
                   [](const auto& a, const auto& b) {
                     return a.source == RemoteSource::kScreen &&
                            b.source != RemoteSource::kScreen;
                   });
  if (!candidates.empty() &&
      candidates.front().source == RemoteSource::kScreen) {
    const auto owner = candidates.front().uid;
    std::stable_sort(candidates.begin(), candidates.end(),
                     [&owner](const auto& a, const auto& b) {
                       const auto rank = [&owner](const auto& track) {
                         return track.source == RemoteSource::kScreen
                                    ? 0
                                    : track.uid == owner ? 1 : 2;
                       };
                       return rank(a) < rank(b);
                     });
  }
  std::vector<RemoteTrack> selected;
  for (const auto& track : candidates) {
    if (std::none_of(
            selected.begin(), selected.end(), [&track](const auto& current) {
              return current.uid == track.uid && current.source == track.source;
            }))
      selected.push_back(track);
    if (selected.size() == 2)
      break;
  }
  return selected;
}
bool ReadyVideoScene(const VideoReceiveStatus& status,
                     std::uint64_t requested_revision) noexcept {
  if (!status.enabled || requested_revision == 0 ||
      status.scene_revision != requested_revision || !status.sink_bound ||
      status.renderer.closed ||
      status.renderer.presenter.status != PresentStatus::kOk ||
      status.renderer.revision == 0 ||
      status.renderer.applied_revision != status.renderer.revision ||
      status.tracks.empty() ||
      status.tracks.size() > status.route_widths.size()) {
    return false;
  }
  for (std::size_t i = 0; i < status.tracks.size(); ++i) {
    if (status.route_widths[i] == 0 || status.route_heights[i] == 0) {
      return false;
    }
  }
  bool visible = false;
  for (const auto& view : status.renderer.views) {
    if (view.id != 0) {
      visible = true;
      if (!view.committed) {
        return false;
      }
    }
  }
  return visible;
}
bool ValidVideoScene(const RenderScene& scene) noexcept {
  if (scene.generation == 0 || scene.revision == 0 || scene.views.size() > 4)
    return false;
  for (std::size_t i = 0; i < scene.views.size(); ++i) {
    const auto& view = scene.views[i];
    // Logical single-output canvas coordinates, without signed overflow.
    if (view.id == 0 || view.id > 4 || view.rect.x < 0 || view.rect.y < 0 ||
        view.rect.width <= 0 || view.rect.height <= 0 ||
        static_cast<std::int64_t>(view.rect.x) + view.rect.width > 16384 ||
        static_cast<std::int64_t>(view.rect.y) + view.rect.height > 16384)
      return false;
    for (const auto* value : {&view.mid, &view.producer_id, &view.uid}) {
      if (value->empty() || value->size() > 256 ||
          std::any_of(value->begin(), value->end(), [](unsigned char byte) {
            return byte < 0x20 || byte == 0x7f;
          }))
        return false;
    }
    for (std::size_t j = 0; j < i; ++j) {
      const auto& other = scene.views[j];
      if (other.id == view.id || other.mid == view.mid ||
          other.producer_id == view.producer_id)
        return false;
    }
  }
  return true;
}
}  // namespace rtc_client::media
