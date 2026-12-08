// Copyright (c) 2026 rtc-rk-win contributors.
/** @file remote_tracks.cpp
 *  @brief Validates identities before a negotiation enters the media queue.
 */
#include "remote_tracks.h"
#include <algorithm>
#include <string>
#include <utility>
namespace rtc_client::engine {
namespace {
bool ReadId(const protocol::Json& object, const char* key, std::string* out) {
  const auto found = object.find(key);
  if (found == object.end() || !found->is_string()) {
    return false;
  }
  const auto& value = found->get_ref<const std::string&>();
  if (value.empty() || value.size() > 256 ||
      std::any_of(value.begin(), value.end(), [](unsigned char byte) {
        return byte < 0x20 || byte == 0x7f;
      })) {
    return false;
  }
  *out = value;
  return true;
}
}  // namespace
std::optional<std::vector<media::RemoteTrack>> ParseRemoteTracks(
    const protocol::Json& data) {
  if (!data.is_object()) {
    return std::nullopt;
  }
  std::vector<media::RemoteTrack> tracks;
  const auto consumers = data.find("consumers");
  if (consumers != data.end()) {
    if (!consumers->is_array() || consumers->size() > 64) {
      return std::nullopt;
    }
    tracks.reserve(consumers->size());
    for (const auto& consumer : *consumers) {
      media::RemoteTrack track;
      std::string kind;
      std::string source;
      if (!consumer.is_object() || !ReadId(consumer, "mid", &track.mid) ||
          !ReadId(consumer, "consumer_id", &track.consumer_id) ||
          !ReadId(consumer, "producer_id", &track.producer_id) ||
          !ReadId(consumer, "uid", &track.uid) ||
          !ReadId(consumer, "kind", &kind) ||
          !ReadId(consumer, "source", &source)) {
        return std::nullopt;
      }
      if (kind == "audio" && source == "mic") {
        track.kind = media::RemoteKind::kAudio;
        track.source = media::RemoteSource::kMicrophone;
      } else if (kind == "video" &&
                 (source == "camera" || source == "screen")) {
        track.kind = media::RemoteKind::kVideo;
        track.source = source == "camera" ? media::RemoteSource::kCamera
                                          : media::RemoteSource::kScreen;
      } else {
        return std::nullopt;
      }
      for (const auto& existing : tracks) {
        if (track.mid == existing.mid ||
            track.consumer_id == existing.consumer_id ||
            track.producer_id == existing.producer_id) {
          return std::nullopt;
        }
      }
      tracks.push_back(std::move(track));
    }
  }
  const auto closed = data.find("closed");
  if (closed != data.end()) {
    if (!closed->is_array() || closed->size() > 64) {
      return std::nullopt;
    }
    std::vector<std::string> seen;
    for (const auto& mid : *closed) {
      const protocol::Json wrapper = {{"mid", mid}};
      std::string value;
      if (!ReadId(wrapper, "mid", &value) ||
          std::find(seen.begin(), seen.end(), value) != seen.end() ||
          std::any_of(tracks.begin(), tracks.end(),
                      [&](const auto& track) { return track.mid == value; })) {
        return std::nullopt;
      }
      seen.push_back(std::move(value));
    }
  }
  return tracks;
}
}  // namespace rtc_client::engine
