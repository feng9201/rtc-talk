// Copyright (c) 2026 rtc-rk-win contributors.
/** @file client_api_test.c
 *  @brief Actual C caller validates ABI, queue limits and teardown.
 */
#include "rtc_client/client_api.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define CHECK_C(condition)                                          \
  do {                                                              \
    if (!(condition)) {                                             \
      fprintf(stderr, "FAIL: line %d: %s\n", __LINE__, #condition); \
      abort();                                                      \
    }                                                               \
  } while (0)

static rtc_client_submission_v1 WaitReceipt(rtc_client_v1* client,
                                            uint64_t request) {
  rtc_client_submission_v1 result = {0};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  for (int index = 0; index < 2000; ++index) {
    const rtc_client_status status =
        rtc_client_v1_poll_submission(client, request, &result);
    if (status == RTC_CLIENT_OK) {
      return result;
    }
    CHECK_C(status == RTC_CLIENT_PENDING);
    const struct timespec delay = {0, 1000000};
    nanosleep(&delay, NULL);
  }
  CHECK_C(0);
  return result;
}

int main(void) {
  CHECK_C(rtc_client_v1_abi_version() == 1);
  rtc_client_output_devices_v1 inventory = {0};
  CHECK_C(rtc_client_v1_list_output_devices(NULL) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_list_output_devices(&inventory) ==
          RTC_CLIENT_ABI_MISMATCH);
#if defined(RTC_TEST_NO_AUDIO)
  inventory.struct_size = sizeof(inventory);
  inventory.abi_version = RTC_CLIENT_ABI_V1;
  inventory.count = 123;
  CHECK_C(rtc_client_v1_list_output_devices(&inventory) ==
          RTC_CLIENT_UNSUPPORTED);
  CHECK_C(inventory.count == 123);
#endif
  /* Do not enumerate actual devices in the portable unit test. */
  rtc_client_v1* client = NULL;
  CHECK_C(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
  CHECK_C(rtc_client_v1_destroy(NULL) == RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_create(NULL, &client) == RTC_CLIENT_INVALID_ARGUMENT);
  const char settings[] =
      "{\"schema_version\":1,"
      "\"endpoint\":\"wss://example.com/talk/v1/ws\",\"command_capacity\":1}";
  rtc_client_options_v1 options = {0};
  options.struct_size = sizeof(options);
  options.abi_version = 2;
  options.settings_json.data = settings;
  options.settings_json.size = sizeof(settings) - 1;
  CHECK_C(rtc_client_v1_create(&options, &client) == RTC_CLIENT_ABI_MISMATCH);
  CHECK_C(client == NULL);
  options.abi_version = RTC_CLIENT_ABI_V1;
  options.struct_size = sizeof(uint32_t);
  CHECK_C(rtc_client_v1_create(&options, &client) == RTC_CLIENT_ABI_MISMATCH);
  options.struct_size = sizeof(options);
  options.settings_json.size = 16385;
  CHECK_C(rtc_client_v1_create(&options, &client) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  const char p2p_settings[] =
      "{\"schema_version\":1,\"endpoint\":\"wss://example.com/"
      "talk/v1/ws\",\"media_mode\":\"p2p\"}";
  options.settings_json.data = p2p_settings;
  options.settings_json.size = sizeof(p2p_settings) - 1;
  CHECK_C(rtc_client_v1_create(&options, &client) == RTC_CLIENT_OK);
  rtc_client_media_mode_v1 legacy_mode = {0};
  legacy_mode.struct_size = sizeof(legacy_mode);
  legacy_mode.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_media_mode(client, &legacy_mode) == RTC_CLIENT_OK);
  CHECK_C(legacy_mode.preference == RTC_CLIENT_PREFERENCE_AUTO);
  CHECK_C(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
  options.settings_json.data = settings;
  options.settings_json.size = sizeof(settings) - 1;
  CHECK_C(rtc_client_v1_create(&options, &client) == RTC_CLIENT_OK);
  CHECK_C(rtc_client_v1_create(&options, &client) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  rtc_client_media_mode_v1 mode = {0};
  mode.actual = 99;
  CHECK_C(rtc_client_v1_media_mode(NULL, &mode) == RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_media_mode(client, NULL) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_media_mode(client, &mode) == RTC_CLIENT_ABI_MISMATCH);
  CHECK_C(mode.actual == 99);
  mode.struct_size = sizeof(mode);
  mode.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_media_mode(client, &mode) == RTC_CLIENT_OK);
  CHECK_C(mode.preference == RTC_CLIENT_PREFERENCE_AUTO);
  CHECK_C(mode.actual == RTC_CLIENT_MODE_UNKNOWN);
  CHECK_C(mode.sfu_supported == 1);
#if defined(RTC_TEST_NO_AUDIO)
  CHECK_C(mode.p2p_supported == 0);
#else
  CHECK_C(mode.p2p_supported == 1);
#endif
  rtc_client_media_transition_v1 transition = {0};
  transition.target = 77;
  CHECK_C(rtc_client_v1_media_transition(client, &transition) ==
          RTC_CLIENT_ABI_MISMATCH);
  CHECK_C(transition.target == 77);
  transition.struct_size = sizeof(transition);
  transition.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_media_transition(NULL, &transition) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_media_transition(client, NULL) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_media_transition(client, &transition) == RTC_CLIENT_OK);
  CHECK_C(transition.target == RTC_CLIENT_MODE_UNKNOWN &&
          transition.phase == 0 && transition.automatic_supported == 0);
  rtc_client_member_details_v1 details = {0};
  details.count = 123;
  CHECK_C(rtc_client_v1_member_details(client, &details) ==
          RTC_CLIENT_ABI_MISMATCH);
  CHECK_C(details.count == 123);
  details.struct_size = sizeof(details);
  details.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_member_details(client, &details) == RTC_CLIENT_OK);
  CHECK_C(details.ready == 0 && details.count == 0);
  rtc_client_video_snapshot_v1 video = {0};
  video.generation = 777;
  CHECK_C(rtc_client_v1_video_snapshot(client, &video) ==
          RTC_CLIENT_ABI_MISMATCH);
  CHECK_C(video.generation == 777);
  video.struct_size = sizeof(video);
  video.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_video_snapshot(client, &video) == RTC_CLIENT_OK);
  CHECK_C(video.enabled == 0 && video.selected == 0 && video.closed == 1);
  rtc_client_video_scene_v1 scene = {0};
  CHECK_C(rtc_client_v1_set_video_scene(client, &scene) ==
          RTC_CLIENT_ABI_MISMATCH);
  scene.struct_size = sizeof(scene);
  scene.abi_version = RTC_CLIENT_ABI_V1;
  scene.generation = scene.revision = 1;
  scene.count = RTC_CLIENT_VIDEO_VIEW_CAPACITY + 1;
  CHECK_C(rtc_client_v1_set_video_scene(client, &scene) == RTC_CLIENT_CAPACITY);
  scene.count = 0;
  CHECK_C(rtc_client_v1_set_video_scene(client, &scene) ==
          RTC_CLIENT_UNSUPPORTED);
  scene.count = 1;
  scene.views[0].id = 1;
  scene.views[0].width = scene.views[0].height = 100;
  scene.views[0].mid.data = NULL;
  scene.views[0].mid.size = 1;
  CHECK_C(rtc_client_v1_set_video_scene(client, &scene) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  rtc_client_text_v1 token = {"test-token", 10};
  CHECK_C(rtc_client_v1_replace_token(client, token, 60000) == RTC_CLIENT_OK);
  CHECK_C(rtc_client_v1_replace_token(client, token, 0) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  token.data = "bad\nvalue";
  token.size = 9;
  CHECK_C(rtc_client_v1_replace_token(client, token, 60000) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_clear_token(client) == RTC_CLIENT_OK);
  CHECK_C(rtc_client_v1_safety_mute(client) == RTC_CLIENT_OK);
  struct ExtendedMembers {
    rtc_client_members_v1 value;
    uint64_t guard;
  } members = {0};
  members.guard = 0x123456789abcdef0ULL;
  CHECK_C(rtc_client_v1_members(client, &members.value) ==
          RTC_CLIENT_ABI_MISMATCH);
  members.value.struct_size = sizeof(members);
  members.value.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_members(client, &members.value) == RTC_CLIENT_OK);
  CHECK_C(members.value.ready == 0 && members.value.count == 0);
  CHECK_C(members.guard == 0x123456789abcdef0ULL);
  uint64_t gain_request = 99;
  CHECK_C(rtc_client_v1_set_output_gain(client, NAN, &gain_request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(gain_request == 0);
  CHECK_C(rtc_client_v1_set_output_gain(client, 1.1, &gain_request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_set_output_gain(client, 0.25, &gain_request) ==
          RTC_CLIENT_OK);
  const rtc_client_submission_v1 gain_receipt =
      WaitReceipt(client, gain_request);
  CHECK_C(gain_receipt.operation_id == 0 &&
          gain_receipt.error == RTC_CLIENT_ERROR_INVALID_STATE);

  struct ExtendedSnapshot {
    rtc_client_snapshot_v1 value;
    uint64_t guard;
  } snapshot = {0};
  snapshot.value.struct_size = sizeof(snapshot);
  snapshot.value.abi_version = RTC_CLIENT_ABI_V1;
  snapshot.guard = 0x123456789abcdef0ULL;
  CHECK_C(rtc_client_v1_snapshot(client, &snapshot.value) == RTC_CLIENT_OK);
  CHECK_C(snapshot.guard == 0x123456789abcdef0ULL);
  CHECK_C(snapshot.value.phase == RTC_CLIENT_IDLE);
  CHECK_C(snapshot.value.room_size == 0 && snapshot.value.room_id[0] == '\0');
  struct ExtendedAudioSnapshot {
    rtc_client_audio_snapshot_v1 value;
    uint64_t guard;
  } audio = {0};
  audio.guard = 0x123456789abcdef0ULL;
  CHECK_C(rtc_client_v1_audio_snapshot(client, &audio.value) ==
          RTC_CLIENT_ABI_MISMATCH);
  audio.value.struct_size = sizeof(audio);
  audio.value.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_audio_snapshot(client, &audio.value) == RTC_CLIENT_OK);
  CHECK_C(audio.guard == 0x123456789abcdef0ULL);
  CHECK_C(audio.value.enabled == 0 && audio.value.resources_closed == 1);
  CHECK_C(audio.value.recording == 0 && audio.value.error == 0);
  CHECK_C(rtc_client_v1_audio_snapshot(NULL, &audio.value) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  rtc_client_capture_snapshot_v1 capture = {0};
  CHECK_C(rtc_client_v1_capture_snapshot(client, &capture) ==
          RTC_CLIENT_ABI_MISMATCH);
  capture.struct_size = sizeof(capture);
  capture.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_capture_snapshot(client, &capture) == RTC_CLIENT_OK);
  CHECK_C(capture.configured == 0 && capture.recording == 0 &&
          capture.resources_closed == 1);
  CHECK_C(capture.transmit_enabled == 0 && capture.blocks == 0);
  CHECK_C(rtc_client_v1_capture_snapshot(NULL, &capture) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  struct ExtendedAudioStatistics {
    rtc_client_audio_statistics_v1 value;
    uint64_t guard;
  } statistics = {0};
  statistics.guard = 0x123456789abcdef0ULL;
  CHECK_C(rtc_client_v1_audio_statistics(client, &statistics.value) ==
          RTC_CLIENT_ABI_MISMATCH);
  statistics.value.struct_size = sizeof(statistics);
  statistics.value.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_audio_statistics(client, &statistics.value) ==
          RTC_CLIENT_OK);
  CHECK_C(statistics.guard == 0x123456789abcdef0ULL);
  CHECK_C(statistics.value.available == 0 && statistics.value.sample_id == 0);
  CHECK_C(rtc_client_v1_audio_statistics(NULL, &statistics.value) ==
          RTC_CLIENT_INVALID_ARGUMENT);

  rtc_client_command_v1 command = {0};
  command.struct_size = sizeof(command);
  command.abi_version = RTC_CLIENT_ABI_V1;
  command.kind = 100;
  uint64_t request = 9;
  CHECK_C(rtc_client_v1_submit(client, &command, &request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(request == 0);
  command.kind = RTC_CLIENT_LEAVE;
  command.reserved = 1;
  CHECK_C(rtc_client_v1_submit(client, &command, &request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  command.reserved = 0;
  command.kind = RTC_CLIENT_JOIN;
  command.room_id.data = "x\0y";
  command.room_id.size = 3;
  CHECK_C(rtc_client_v1_submit(client, &command, &request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  command.room_id.size = 65;
  CHECK_C(rtc_client_v1_submit(client, &command, &request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  command.room_id.size = 0;
  command.kind = RTC_CLIENT_LEAVE;
  command.display.data = "unused";
  command.display.size = 6;
  CHECK_C(rtc_client_v1_submit(client, &command, &request) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  command.display.size = 0;
  CHECK_C(rtc_client_v1_submit(client, &command, &request) == RTC_CLIENT_OK);
  uint64_t second = 0;
  CHECK_C(rtc_client_v1_submit(client, &command, &second) ==
          RTC_CLIENT_CAPACITY);
  command.kind = RTC_CLIENT_SHUTDOWN;
  uint64_t shutdown = 0;
  CHECK_C(rtc_client_v1_submit(client, &command, &shutdown) == RTC_CLIENT_OK);
  CHECK_C(shutdown != request);
  CHECK_C(rtc_client_v1_submit(client, &command, &second) == RTC_CLIENT_OK);
  CHECK_C(second == shutdown);
  const rtc_client_submission_v1 receipt = WaitReceipt(client, request);
  CHECK_C(receipt.operation_id == 0);
  CHECK_C(receipt.error == RTC_CLIENT_ERROR_INVALID_STATE ||
          receipt.error == RTC_CLIENT_ERROR_STOPPED);
  rtc_client_submission_v1 output = {0};
  output.struct_size = sizeof(output);
  output.abi_version = RTC_CLIENT_ABI_V1;
  CHECK_C(rtc_client_v1_poll_submission(client, request, &output) ==
          RTC_CLIENT_NOT_FOUND);
  const rtc_client_submission_v1 stopped = WaitReceipt(client, shutdown);
  CHECK_C(stopped.operation_id != 0 && stopped.error == RTC_CLIENT_ERROR_NONE);
  CHECK_C(WaitReceipt(client, shutdown).operation_id == stopped.operation_id);
  rtc_client_result_v1 result = {0};
  result.struct_size = sizeof(result);
  result.abi_version = RTC_CLIENT_ABI_V1;
  for (int index = 0; index < 2000; ++index) {
    const rtc_client_status status = rtc_client_v1_poll_result(client, &result);
    if (status == RTC_CLIENT_OK) {
      break;
    }
    CHECK_C(status == RTC_CLIENT_EMPTY);
    const struct timespec delay = {0, 1000000};
    nanosleep(&delay, NULL);
  }
  CHECK_C(result.operation_id == stopped.operation_id);
  CHECK_C(result.command == RTC_CLIENT_SHUTDOWN && result.error == 0);
  CHECK_C(result.transport_closed == 1);
  CHECK_C(rtc_client_v1_poll_result(client, &result) == RTC_CLIENT_EMPTY);
  CHECK_C(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
  CHECK_C(client == NULL);
  const char plain[] =
      "{\"schema_version\":1,\"endpoint\":\"ws://example.com/talk/v1/ws\"}";
  options.settings_json.data = plain;
  options.settings_json.size = sizeof(plain) - 1;
  CHECK_C(rtc_client_v1_create(&options, &client) == RTC_CLIENT_CONFIGURATION);
  CHECK_C(rtc_client_v1_create_development(&options, 0, &client) ==
          RTC_CLIENT_CONFIGURATION);
  CHECK_C(rtc_client_v1_create_development(&options, 2, &client) ==
          RTC_CLIENT_INVALID_ARGUMENT);
  CHECK_C(rtc_client_v1_create_development(&options, 1, &client) ==
          RTC_CLIENT_OK);
  CHECK_C(rtc_client_v1_destroy(&client) == RTC_CLIENT_OK);
  puts("PASS");
  return 0;
}
