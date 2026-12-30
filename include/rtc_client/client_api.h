// Copyright (c) 2026 rtc-rk-win contributors.
/** @file client_api.h
 *  @brief Versioned C session, receive state and bounded playback inventory
 * API.
 */
#ifndef RTC_RK_CLIENT_CLIENT_API_H_
#define RTC_RK_CLIENT_CLIENT_API_H_

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RTC_CLIENT_ABI_V1 1u

typedef struct rtc_client_v1 rtc_client_v1;
typedef uint32_t rtc_client_status;
enum {
  RTC_CLIENT_OK = 0,
  RTC_CLIENT_PENDING = 1,
  RTC_CLIENT_EMPTY = 2,
  RTC_CLIENT_INVALID_ARGUMENT = 3,
  RTC_CLIENT_ABI_MISMATCH = 4,
  RTC_CLIENT_CONFIGURATION = 5,
  RTC_CLIENT_CAPACITY = 6,
  RTC_CLIENT_NOT_FOUND = 7,
  RTC_CLIENT_INTERNAL = 8,
  RTC_CLIENT_UNSUPPORTED = 9
};

/* Operation errors are independent from synchronous API statuses. */
enum {
  RTC_CLIENT_ERROR_NONE = 0,
  RTC_CLIENT_ERROR_INVALID_ARGUMENT = 1,
  RTC_CLIENT_ERROR_INVALID_STATE = 2,
  RTC_CLIENT_ERROR_BUSY = 3,
  RTC_CLIENT_ERROR_CAPACITY = 4,
  RTC_CLIENT_ERROR_STOPPED = 5,
  RTC_CLIENT_ERROR_PORT_REJECTED = 6,
  RTC_CLIENT_ERROR_NETWORK = 7,
  RTC_CLIENT_ERROR_UNAUTHORIZED = 8,
  RTC_CLIENT_ERROR_TIMEOUT = 9,
  RTC_CLIENT_ERROR_CANCELLED = 10,
  RTC_CLIENT_ERROR_INTERNAL = 11,
  RTC_CLIENT_ERROR_CONFIGURATION = 12,
  RTC_CLIENT_ERROR_PROTOCOL = 13,
  RTC_CLIENT_ERROR_TLS = 14,
  RTC_CLIENT_ERROR_FORBIDDEN = 15,
  RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT = 16
};
enum {
  RTC_CLIENT_CONNECT = 0,
  RTC_CLIENT_JOIN = 1,
  RTC_CLIENT_LEAVE = 2,
  RTC_CLIENT_DISCONNECT = 3,
  RTC_CLIENT_SHUTDOWN = 4,
  RTC_CLIENT_SET_OUTPUT_GAIN = 5
};
enum {
  RTC_CLIENT_IDLE = 0,
  RTC_CLIENT_CONNECTING = 1,
  RTC_CLIENT_READY = 2,
  RTC_CLIENT_JOINING = 3,
  RTC_CLIENT_JOINED = 4,
  RTC_CLIENT_LEAVING = 5,
  RTC_CLIENT_CLOSING = 6,
  RTC_CLIENT_STOPPED = 7,
  RTC_CLIENT_FAILED = 8
};

/* Negotiated mode only: does not imply audio/video readiness. Unknown outside
 * a validated joined session. Additive API; existing structures are unchanged.
 */
enum {
  RTC_CLIENT_PREFERENCE_AUTO = 0,
  RTC_CLIENT_PREFERENCE_SFU = 1,
  RTC_CLIENT_PREFERENCE_P2P =
      2 /* Reserved legacy value; not a supported option. */
};
enum {
  RTC_CLIENT_MODE_UNKNOWN = 0,
  RTC_CLIENT_MODE_SFU = 1,
  RTC_CLIENT_MODE_P2P = 2
};
typedef struct rtc_client_media_mode_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t revision;
  uint64_t generation;
  uint32_t preference;
  uint32_t actual;
  uint32_t sfu_supported;
  uint32_t p2p_supported;
} rtc_client_media_mode_v1;
rtc_client_status rtc_client_v1_media_mode(rtc_client_v1* client,
                                           rtc_client_media_mode_v1* output);

/* phase: 0 stable, 1 blank, 2 suspend, 3 prepare, 4 negotiate,
 * 5 inspect, 6 commit, 7 retire, 8 resume, 9 rollback. */
typedef struct rtc_client_media_transition_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t revision;
  uint64_t generation;
  uint32_t target;
  uint32_t phase;
  uint32_t error;
  uint32_t automatic_supported;
} rtc_client_media_transition_v1;
rtc_client_status rtc_client_v1_media_transition(
    rtc_client_v1* client, rtc_client_media_transition_v1* output);

typedef struct rtc_client_text_v1 {
  const char* data;
  uint32_t size;
} rtc_client_text_v1;

typedef struct rtc_client_options_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  rtc_client_text_v1 settings_json;
} rtc_client_options_v1;

typedef struct rtc_client_command_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint32_t kind;
  uint32_t reserved;
  rtc_client_text_v1 room_id;
  rtc_client_text_v1 display;
} rtc_client_command_v1;

typedef struct rtc_client_submission_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t operation_id;
  uint32_t error;
  uint32_t reused;
} rtc_client_submission_v1;

typedef struct rtc_client_result_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t operation_id;
  uint64_t generation;
  uint32_t command;
  uint32_t error;
  uint32_t cleanup_error;
  uint32_t transport_closed;
} rtc_client_result_v1;

typedef struct rtc_client_snapshot_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t revision;
  uint64_t generation;
  uint64_t active_operation;
  uint32_t phase;
  uint32_t last_error;
  uint32_t cleanup_error;
  uint32_t transport_closed;
  uint32_t shutdown_requested;
  uint32_t room_size;
  char room_id[65]; /* Confirmed room, at most 64 bytes plus NUL. */
} rtc_client_snapshot_v1;

/* Audio errors: 0 none, 1 invalid configuration, 2 device, 3 SDP,
 * 4 timeout, 5 network, 6 internal. States are not acoustic verification. */
typedef struct rtc_client_audio_snapshot_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t generation;
  uint64_t answers;
  uint32_t enabled;
  uint32_t resources_closed;
  uint32_t error;
  uint32_t audio_tracks;
  uint32_t configured_channels;
  uint32_t connected;
  uint32_t playing;
  uint32_t recording;
} rtc_client_audio_snapshot_v1;

/* Available bits: 1 packets, 2 bytes, 4 lost, 8 max jitter (seconds).
 * Clear bits mean unavailable, never zero measurements. sample_id=0 means no
 * successful report. Counters are current inbound audio streams, not a session
 * history; key samples by generation and sample_id. Existing ABI structs stay
 * unchanged.
 */
typedef struct rtc_client_audio_statistics_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t generation;
  uint64_t sample_id;
  uint64_t packets;
  uint64_t bytes;
  int64_t lost;
  double max_jitter_seconds;
  uint32_t streams;
  uint32_t available;
} rtc_client_audio_statistics_v1;
#define RTC_CLIENT_AUDIO_PACKETS_AVAILABLE 1u
#define RTC_CLIENT_AUDIO_BYTES_AVAILABLE 2u
#define RTC_CLIENT_AUDIO_LOSS_AVAILABLE 4u
#define RTC_CLIENT_AUDIO_JITTER_AVAILABLE 8u

uint32_t rtc_client_v1_abi_version(void);
#define RTC_CLIENT_MAX_ROOM_MEMBERS 64u
typedef struct rtc_client_member_v1 {
  char uid[257];
  char display[257];
} rtc_client_member_v1;
typedef struct rtc_client_members_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint64_t revision;
  uint64_t generation;
  uint32_t ready;
  uint32_t count;
  rtc_client_member_v1 members[RTC_CLIENT_MAX_ROOM_MEMBERS];
} rtc_client_members_v1;
#define RTC_CLIENT_MEMBER_MUTED 1u
#define RTC_CLIENT_MEMBER_SPEAKING 2u
#define RTC_CLIENT_MEMBER_CAMERA 4u
#define RTC_CLIENT_MEMBER_SCREEN 8u
#define RTC_CLIENT_MEMBER_HOST 16u
#define RTC_CLIENT_MEMBER_LEVEL 32u
typedef struct rtc_client_member_detail_v1 {
  rtc_client_member_v1 identity;
  uint32_t known, flags;
  double level;
} rtc_client_member_detail_v1;
typedef struct rtc_client_member_details_v1 {
  uint32_t struct_size, abi_version;
  uint64_t revision, generation;
  uint32_t ready, count;
  uint32_t talk_mode, floor_known, has_floor;
  rtc_client_member_detail_v1 members[RTC_CLIENT_MAX_ROOM_MEMBERS];
} rtc_client_member_details_v1;
/* known bits distinguish missing facts from false/zero. Atomic identity and
 * media snapshot; level is unavailable after its server observation expires. */
rtc_client_status rtc_client_v1_member_details(
    rtc_client_v1* client, rtc_client_member_details_v1* output);
/* Atomic cached presence including self. ready=0 means unavailable, not empty.
 */
rtc_client_status rtc_client_v1_members(rtc_client_v1* client,
                                        rtc_client_members_v1* output);
/* Cached local capture only; counters are normalized PCM, never RTP evidence.
 * Configuring capture does not enable transmitting microphone audio. */
typedef struct rtc_client_capture_snapshot_v1 {
  uint32_t struct_size, abi_version;
  uint64_t generation;
  uint32_t configured, recording, resources_closed, error;
  uint64_t blocks, samples, nonzero_samples;
  uint32_t peak, hardware_rate, hardware_channels, hardware_bits;
  uint32_t normalized_rate, normalized_channels, normalized_bits;
  uint32_t transmit_enabled, counters_available;
} rtc_client_capture_snapshot_v1;
rtc_client_status rtc_client_v1_capture_snapshot(
    rtc_client_v1* client, rtc_client_capture_snapshot_v1* output);

#define RTC_CLIENT_OUTPUT_DEVICE_CAPACITY 256u
#define RTC_CLIENT_OUTPUT_DEVICE_TEXT_CAPACITY 257u
typedef struct rtc_client_output_device_v1 {
  char identity[RTC_CLIENT_OUTPUT_DEVICE_TEXT_CAPACITY];
  char name[RTC_CLIENT_OUTPUT_DEVICE_TEXT_CAPACITY];
} rtc_client_output_device_v1;
typedef struct rtc_client_output_devices_v1 {
  uint32_t struct_size;
  uint32_t abi_version;
  uint32_t count;
  uint32_t unavailable_entries;
  rtc_client_output_device_v1 devices[RTC_CLIENT_OUTPUT_DEVICE_CAPACITY];
} rtc_client_output_devices_v1;
/* Blocking inventory only: call on a configuration worker, outside a session.
 * Does not start playback/capture. Unsupported builds return UNSUPPORTED.
 * On failure output is unchanged; capacity failures never truncate inventory.
 */
rtc_client_status rtc_client_v1_list_output_devices(
    rtc_client_output_devices_v1* output);

#define RTC_CLIENT_VIDEO_VIEW_CAPACITY 4u
typedef struct rtc_client_video_view_v1 {
  uint32_t id;
  int32_t x, y, width, height;
  rtc_client_text_v1 mid, producer_id, uid;
} rtc_client_video_view_v1;
typedef struct rtc_client_video_scene_v1 {
  uint32_t struct_size, abi_version;
  uint64_t generation, revision;
  uint32_t count;
  rtc_client_video_view_v1 views[RTC_CLIENT_VIDEO_VIEW_CAPACITY];
} rtc_client_video_scene_v1;
typedef struct rtc_client_video_state_v1 {
  uint32_t id, committed;
} rtc_client_video_state_v1;
#define RTC_CLIENT_VIDEO_ROUTE_CAPACITY 2u
typedef struct rtc_client_video_route_v1 {
  char mid[257], producer_id[257], uid[257];
  uint32_t source, width, height;
} rtc_client_video_route_v1;
typedef struct rtc_client_video_snapshot_v1 {
  uint32_t struct_size, abi_version;
  uint64_t generation, scene_revision, requested_revision, completed_revision;
  uint32_t enabled, closed, scene_error, presenter_status;
  uint32_t selected, source;
  char mid[257], producer_id[257], uid[257];
  rtc_client_video_state_v1 views[RTC_CLIENT_VIDEO_VIEW_CAPACITY];
  uint64_t accepted_frames, rejected_frames, unsupported_frames;
  uint64_t packets, bytes, decoded_frames, submitted_frames, released_frames;
  uint32_t width, height, statistics_available;
  uint64_t decoder_configured, decoder_inputs, decoder_outputs, decoder_faults;
  int32_t decoder_code, decoder_native_code;
  uint64_t decoder_created, all_packets, all_bytes, received_frames,
      pli_requests;
  uint32_t inbound_streams, inbound_available, report_received, sink_bound;
  uint32_t route_count;
  rtc_client_video_route_v1 routes[RTC_CLIENT_VIDEO_ROUTE_CAPACITY];
} rtc_client_video_snapshot_v1;
/* Cached state only. Committed means compositor processed commit, not physical
 * display evidence. selected=0 means no authoritative video route available.
 * source: 1 camera, 2 screen. Error/status values documented in docs/api.md.
 */
rtc_client_status rtc_client_v1_video_snapshot(
    rtc_client_v1* client, rtc_client_video_snapshot_v1* output);
/* Latest desired scene, copied on admission. OK is not completion; observe
 * revisions/errors in video_snapshot. Intermediate pending scenes may be
 * superseded. Empty scene hides video. Restore opaque Qt BEFORE submitting.
 */
rtc_client_status rtc_client_v1_set_video_scene(
    rtc_client_v1* client, const rtc_client_video_scene_v1* scene);

/* All structs must initialize struct_size and abi_version, including outputs.
 * Larger structs are accepted; only the v1 prefix is read/written.
 * Inputs are copied. No pointers in caller-owned outputs refer to the library.
 * All calls except destroy can run concurrently while the handle is alive.
 */
/* output must point to a caller-owned, initially null handle. */
rtc_client_status rtc_client_v1_create(const rtc_client_options_v1* options,
                                       rtc_client_v1** output);
/* Explicit development path; allow_plaintext must be 0 or 1. The regular
 * create always rejects WS. WSS certificate verification is never disabled.
 */
rtc_client_status rtc_client_v1_create_development(
    const rtc_client_options_v1* options, uint32_t allow_plaintext,
    rtc_client_v1** output);
/* Opt in to same-handle reconnect. Keep the handle scoped to one identity
 * and room. Destroy or shut down when abandoning a retry. */
rtc_client_status rtc_client_v1_create_recoverable(
    const rtc_client_options_v1* options, uint32_t allow_plaintext,
    rtc_client_v1** output);
/* Remaining server resume budget in milliseconds. -1 if no budget applies. */
rtc_client_status rtc_client_v1_recovery_remaining_ms(rtc_client_v1* client,
                                                      int64_t* output);
/* TTL is 1..86400000 milliseconds, measured from this call by steady clock.
 * Caller must derive it conservatively from validated identity information.
 */
rtc_client_status rtc_client_v1_replace_token(rtc_client_v1* client,
                                              rtc_client_text_v1 token,
                                              uint32_t ttl_ms);
rtc_client_status rtc_client_v1_clear_token(rtc_client_v1* client);
rtc_client_status rtc_client_v1_submit(rtc_client_v1* client,
                                       const rtc_client_command_v1* command,
                                       uint64_t* request_id);
/* Normal receipts are consumed on OK. Shutdown receipt remains repeatable. */
rtc_client_status rtc_client_v1_poll_submission(
    rtc_client_v1* client, uint64_t request_id,
    rtc_client_submission_v1* output);
rtc_client_status rtc_client_v1_poll_result(rtc_client_v1* client,
                                            rtc_client_result_v1* output);
rtc_client_status rtc_client_v1_snapshot(rtc_client_v1* client,
                                         rtc_client_snapshot_v1* output);
rtc_client_status rtc_client_v1_safety_mute(rtc_client_v1* client);
rtc_client_status rtc_client_v1_audio_snapshot(
    rtc_client_v1* client, rtc_client_audio_snapshot_v1* output);
rtc_client_status rtc_client_v1_audio_statistics(
    rtc_client_v1* client, rtc_client_audio_statistics_v1* output);
/* Admission only. Consume the usual poll_submission/poll_result, command=5. */
rtc_client_status rtc_client_v1_set_output_gain(rtc_client_v1* client,
                                                double gain,
                                                uint64_t* request_id);
/* Exclusive lifetime operation. Requests Shutdown and joins; null is safe.
 * Drain shutdown terminal results before destroy if they must be inspected.
 */
rtc_client_status rtc_client_v1_destroy(rtc_client_v1** client);

#ifdef __cplusplus
}  // extern "C"
#endif
#endif  // RTC_RK_CLIENT_CLIENT_API_H_
