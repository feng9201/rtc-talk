// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receiver.h
 *  @brief Typed media boundary with opt-in local capture, no SDK/protocol JSON.
 */
#ifndef RTC_RK_CLIENT_MEDIA_RECEIVER_H_
#define RTC_RK_CLIENT_MEDIA_RECEIVER_H_

#include <atomic>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/media/audio_capture.h"
#include "rtc_client/media/peer_negotiation.h"
#include "rtc_client/media/receive_statistics.h"
#include "rtc_client/media/remote_track.h"
#include "rtc_client/media/video_receive.h"

namespace rtc_client::media {

enum class ReceiveError {
  kNone,
  kInvalidArgument,
  kDevice,
  kSdp,
  kTimeout,
  kNetwork,
  kInternal
};
enum class MediaPathKind { kSfu, kP2p };
struct PreparedPath {
  ReceiveError error = ReceiveError::kInvalidArgument;
  std::uint64_t id = 0;
};
struct OutputProfile {
  std::string identity;   // Exact GUID, or full ADM name when GUID is absent.
  unsigned channels = 2;  // This qualified RK receiver accepts stereo only.
  double gain = 0.25;     // Digital only. Never changes an ALSA mixer.
};
struct CaptureProfile {
  std::string identity;  // Exact ALSA hardware identity; use stable CARD name.
  unsigned channels = 1;
};
struct IceServer {
  std::vector<std::string> urls;
  std::string username;
  std::string credential;
};
struct ReceiverOptions {
  OutputProfile output;
  std::vector<IceServer> ice_servers;
  std::optional<WaylandCanvas> video = std::nullopt;
  std::uint64_t generation = 0;
  std::optional<CaptureProfile> capture = std::nullopt;
  std::shared_ptr<MicrophoneGate> capture_gate = nullptr;
  // Per generation. Shared with the owner thread, never reset for a new job.
  std::shared_ptr<const std::atomic<bool>> cancelled = nullptr;
};
struct OutputDevice {
  std::string identity;
  std::string name;
};
struct OutputDevices {
  ReceiveError error = ReceiveError::kNone;
  std::vector<OutputDevice> devices;
  std::uint32_t unavailable_entries = 0;
};
struct ReceiveAnswer {
  ReceiveError error = ReceiveError::kNone;
  std::string sdp;  // Internal only; never log or expose in application state.
};
struct ReceiveSnapshot {
  AudioStatistics statistics;
  ReceiveError error = ReceiveError::kNone;
  std::uint32_t audio_tracks = 0;
  std::uint32_t configured_channels = 0;  // Queried ADM state, not PCM timing.
  bool connected = false;
  bool playing = false;
  bool recording = false;
  VideoReceiveStatus video;
  CaptureSnapshot capture;
  bool disconnected = false;
};
/** Cached control-plane view; closed only acknowledges actual destruction. */
struct ReceiveStatus {
  ReceiveSnapshot backend;
  std::uint64_t generation = 0;
  std::uint64_t answers = 0;
  bool enabled = false;
  bool resources_closed = true;
};

bool ValidReceiverOptions(const ReceiverOptions& options) noexcept;

/** All methods/destruction on the dedicated media owner thread. Local capture
 * is explicitly opt-in and gated; no local track or publisher exists yet.
 * Snapshot states are not acoustic evidence.
 * This internal C++ ABI requires the same approved compiler/STL as the host.
 */
class AudioReceiver {
 public:
  AudioReceiver() = default;
  virtual ~AudioReceiver() = default;
  AudioReceiver(const AudioReceiver&) = delete;
  AudioReceiver& operator=(const AudioReceiver&) = delete;
  AudioReceiver(AudioReceiver&&) = delete;
  AudioReceiver& operator=(AudioReceiver&&) = delete;
  virtual std::uint64_t active_path() const { return 0; }
  virtual ReceiveError SuspendVideo(bool) { return ReceiveError::kNone; }
  virtual PreparedPath PreparePath(MediaPathKind) { return {}; }
  virtual ReceiveSnapshot SnapshotPath(std::uint64_t) {
    ReceiveSnapshot result;
    result.error = ReceiveError::kInvalidArgument;
    return result;
  }
  virtual ReceiveError SelectPath(std::uint64_t) {
    return ReceiveError::kInvalidArgument;
  }
  virtual ReceiveError RetirePath(std::uint64_t) {
    return ReceiveError::kInvalidArgument;
  }
  virtual ReceiveAnswer AnswerPath(std::uint64_t, const std::string&,
                                   const std::vector<RemoteTrack>&) {
    return {ReceiveError::kInvalidArgument, {}};
  }
  virtual ReceiveAnswer CreateOfferPath(std::uint64_t, bool) {
    return {ReceiveError::kInvalidArgument, {}};
  }
  virtual ReceiveError ApplyAnswerPath(std::uint64_t, const std::string&,
                                       const std::vector<RemoteTrack>&) {
    return ReceiveError::kInvalidArgument;
  }
  virtual ReceiveError UpdateTracksPath(std::uint64_t,
                                        const std::vector<RemoteTrack>&) {
    return ReceiveError::kInvalidArgument;
  }
  virtual ReceiveError AddCandidatePath(std::uint64_t, const PeerCandidate&) {
    return ReceiveError::kInvalidArgument;
  }
  virtual PeerEvents TakePathEvents(std::uint64_t) { return {{}, true}; }
  virtual ReceiveAnswer Answer(const std::string& offer) = 0;
  // Transitional audio-only adapter: video receivers must override this hook
  // and route using the full authoritative snapshot, not inferred track order.
  virtual ReceiveAnswer AnswerWithTracks(
      const std::string& offer, const std::vector<RemoteTrack>& tracks) {
    (void)tracks;
    return Answer(offer);
  }
  // Called on the media owner thread. Admission is not presentation success;
  // snapshots carry the applied scene revision and compositor commit state.
  virtual ReceiveError SetVideoScene(const RenderScene&) {
    return ReceiveError::kInvalidArgument;
  }
  // Cheap cached video state only; do not query audio devices or GetStats
  // while acknowledging a geometry change.
  virtual VideoReceiveStatus video_status() { return {}; }
  virtual ReceiveSnapshot snapshot() = 0;
  virtual ReceiveError SetOutputGain(double gain) = 0;
};

#if defined(__GNUC__)
#define RTC_RECEIVER_API __attribute__((visibility("default")))
#else
#define RTC_RECEIVER_API
#endif
/** Enumeration initializes ALSA only; never opens capture or starts playback.
 */
RTC_RECEIVER_API OutputDevices ListWebRtcOutputDevices();
RTC_RECEIVER_API std::unique_ptr<AudioReceiver> MakeWebRtcReceiver(
    const ReceiverOptions& options, ReceiveError* error);
#undef RTC_RECEIVER_API

}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_RECEIVER_H_
