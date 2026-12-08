#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace rtcwin::domain {

enum class ConnectionPhase {
  Disconnected,
  Connecting,
  Ready,
  Reconnecting,
  Failed,
};

enum class JoinPhase {
  NotJoined,
  Joining,
  Joined,
  Leaving,
};

enum class RoomRole {
  Host,
  Member,
};

enum class TalkMode {
  Free,
  Ptt,
  Moderated,
};

enum class MediaModePreference {
  Auto,
  Sfu,
  P2p,
};

enum class VideoSource {
  Camera,
  Screen,
};

struct VideoStreamKey {
  std::string uid;
  VideoSource source = VideoSource::Camera;
};

inline bool operator==(const VideoStreamKey& left,
                       const VideoStreamKey& right) {
  return left.uid == right.uid && left.source == right.source;
}

inline bool operator!=(const VideoStreamKey& left,
                       const VideoStreamKey& right) {
  return !(left == right);
}

enum class AudioBackend {
  Wasapi,
  Fake,
  None,
};

enum class AudioSource {
  Microphone,
  System,
};

enum class PanelTab {
  Members,
  Devices,
  Status,
};

enum class StageLayout {
  Grid,
  Focus,
};

enum class StageFilter {
  All,
  VideoOnly,
};

enum class ErrorDomain {
  Validation,
  Authentication,
  Permission,
  Network,
  Protocol,
  Device,
  Media,
  Session,
  Storage,
  Internal,
};

enum class RecoveryAction {
  None,
  Retry,
  ChooseDevice,
  Reauthenticate,
  ChangeNetwork,
  RejoinRoom,
};

struct AppError {
  ErrorDomain domain = ErrorDomain::Internal;
  int code = 0;
  RecoveryAction action = RecoveryAction::None;
  bool retryable = false;
  std::string operation;
  std::string message;
  std::string detail;
};

struct CameraResolution {
  int width = 0;
  int height = 0;
};

struct CameraDevice {
  std::string id;
  std::string name;
  bool available = true;
  std::vector<CameraResolution> resolutions;
};

struct AudioDevice {
  std::string id;
  std::string name;
  bool is_default = false;
  bool available = true;
};

struct DesktopSource {
  std::string id;
  std::string title;
  bool window = false;
};

struct DeviceSelection {
  int camera_width = 1280;
  int camera_height = 720;
  bool screen_native_resolution = false;
  std::string recording_device;
  std::string playout_device;
  std::string system_audio_device;
  std::string camera_device;
  std::string screen_source;
  bool screen_source_window = false;
};

struct PrejoinOptions {
  int camera_width = 1280;
  int camera_height = 720;
  bool screen_native_resolution = false;
  std::string signaling_url;
  std::string user_id;
  std::string room_id;
  std::string token;
  bool fetch_dev_token = false;
  AudioBackend audio_backend = AudioBackend::Wasapi;
  AudioSource audio_source = AudioSource::Microphone;
  MediaModePreference media_mode = MediaModePreference::Auto;
  TalkMode talk_mode = TalkMode::Free;
  int volume = 60;
  std::string recording_device;
  std::string playout_device;
  std::string system_audio_device;
  std::string camera_device;
};

struct PeerState {
  std::string uid;
  std::string display_name;
  RoomRole role = RoomRole::Member;
  bool audio_muted = true;
  bool speaking = false;
  bool camera_on = false;
  bool screen_on = false;
  double audio_level = 0.0;
};

struct FloorState {
  std::string holder_uid;
  std::vector<std::string> queue;
  bool self_has_floor = false;
  std::int64_t expires_in_ms = 0;
  std::int64_t deadline_epoch_ms = 0;
};

struct RoomPolicy {
  TalkMode talk_mode = TalkMode::Free;
  int max_speakers = 0;
  int ptt_max_hold_seconds = 60;
  bool ptt_queue = true;
  MediaModePreference media_mode = MediaModePreference::Auto;
  bool p2p_allow_relay = true;
  int max_peers = 20;
  bool video_enabled = true;
  int video_max_publishers = 9;
};

struct RoomPolicyPatch {
  std::optional<TalkMode> talk_mode;
  std::optional<int> max_speakers;
  std::optional<int> ptt_max_hold_seconds;
  std::optional<bool> ptt_queue;
  std::optional<MediaModePreference> media_mode;
  std::optional<bool> p2p_allow_relay;
  std::optional<int> max_peers;
  std::optional<bool> video_enabled;
  std::optional<int> video_max_publishers;
};

struct VideoStreamState {
  std::string mid;
  std::string uid;
  VideoSource source = VideoSource::Camera;
  bool producer_paused = true;
  bool receiving = false;
  std::int64_t last_frame_ms = 0;
};

struct VideoFrame {
  std::string uid;
  std::string mid;
  VideoSource source = VideoSource::Camera;
  int width = 0;
  int height = 0;
  int stride_y = 0;
  int stride_u = 0;
  int stride_v = 0;
  std::vector<std::uint8_t> y;
  std::vector<std::uint8_t> u;
  std::vector<std::uint8_t> v;
  std::int64_t timestamp_us = 0;
  // Process-local callback arrival time, separate from the media timestamp.
  std::int64_t client_received_us = 0;
};

struct MediaStats {
  bool available = false;
  std::int64_t packets_lost = 0;
  double rtt_ms = -1.0;
  double jitter_ms = -1.0;
  double loss_percent = -1.0;
  double bitrate_bps = 0.0;
  double available_outgoing_bitrate_bps = -1.0;
  std::string candidate_pair;
};

struct SessionSnapshot {
  ConnectionPhase connection = ConnectionPhase::Disconnected;
  JoinPhase join = JoinPhase::NotJoined;
  std::string room_id;
  std::string self_uid;
  std::string self_display_name;
  RoomRole self_role = RoomRole::Member;
  std::string media_mode;
  std::string selected_uid;
  AudioSource audio_source = AudioSource::Microphone;
  TalkMode talk_mode = TalkMode::Free;
  RoomPolicy policy;
  FloorState floor;
  std::vector<PeerState> peers;
  std::vector<VideoStreamState> streams;
  bool mic_muted = true;
  bool camera_on = false;
  bool sharing = false;
  bool deafened = false;
  bool media_enabled = false;
  double self_audio_level = 0.0;
  DeviceSelection devices;
  MediaStats media_stats;
  std::optional<AppError> last_error;
};

inline bool IsHost(const SessionSnapshot& state) {
  return state.self_role == RoomRole::Host;
}

inline bool CanUseRoomControls(const SessionSnapshot& state) {
  return state.join == JoinPhase::Joined &&
         state.connection == ConnectionPhase::Ready;
}

inline std::string TalkModeName(TalkMode mode) {
  switch (mode) {
    case TalkMode::Free:
      return "free";
    case TalkMode::Ptt:
      return "ptt";
    case TalkMode::Moderated:
      return "moderated";
  }
  return "free";
}

inline std::string MediaModeName(MediaModePreference mode) {
  switch (mode) {
    case MediaModePreference::Auto:
      return "auto";
    case MediaModePreference::Sfu:
      return "sfu";
    case MediaModePreference::P2p:
      return "p2p";
  }
  return "auto";
}

inline std::string VideoSourceName(VideoSource source) {
  return source == VideoSource::Screen ? "screen" : "camera";
}

inline std::string VideoStreamKeyName(const VideoStreamKey& key) {
  return key.uid + "|" + VideoSourceName(key.source);
}

}  // namespace rtcwin::domain
