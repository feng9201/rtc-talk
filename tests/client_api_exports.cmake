cmake_minimum_required(VERSION 3.20)
if(NOT EXISTS "${RTC_API_LIBRARY}" OR NOT EXISTS "${RTC_NM}")
  message(FATAL_ERROR "Client API export check requires library and nm")
endif()
execute_process(COMMAND "${RTC_NM}" -D --defined-only "${RTC_API_LIBRARY}"
  RESULT_VARIABLE result OUTPUT_VARIABLE symbols ERROR_VARIABLE error)
if(NOT result EQUAL 0)
  message(FATAL_ERROR "Cannot read client API exports")
endif()
set(expected
  rtc_client_v1_recovery_remaining_ms
  rtc_client_v1_create_recoverable
  rtc_client_v1_capture_snapshot
  rtc_client_v1_media_transition
  rtc_client_v1_media_mode rtc_client_v1_abi_version rtc_client_v1_create rtc_client_v1_create_development rtc_client_v1_replace_token
  rtc_client_v1_clear_token rtc_client_v1_submit rtc_client_v1_poll_submission
  rtc_client_v1_poll_result rtc_client_v1_snapshot rtc_client_v1_safety_mute
  rtc_client_v1_destroy rtc_client_v1_audio_snapshot rtc_client_v1_audio_statistics rtc_client_v1_set_output_gain rtc_client_v1_members rtc_client_v1_list_output_devices rtc_client_v1_video_snapshot rtc_client_v1_set_video_scene rtc_client_v1_member_details)
string(REPLACE "\n" ";" lines "${symbols}")
foreach(line IN LISTS lines)
  if(line MATCHES "[ \t]([A-Za-z_][A-Za-z_0-9]*)(@@RTC_CLIENT_1)?$")
    set(symbol "${CMAKE_MATCH_1}")
    if(symbol STREQUAL "RTC_CLIENT_1")
      continue()
    endif()
    if(NOT symbol IN_LIST expected)
      message(FATAL_ERROR "Unexpected client API export: ${symbol}")
    endif()
    list(REMOVE_ITEM expected "${symbol}")
  endif()
endforeach()
if(expected)
  message(FATAL_ERROR "Missing client API exports: ${expected}")
endif()
message(STATUS "Only the approved versioned C API functions are exported")
