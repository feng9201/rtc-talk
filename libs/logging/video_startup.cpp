// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_startup.cpp
 *  @brief Low-rate stage timestamps through the existing asynchronous logger.
 */
#include "rtc_client/logging/video_startup.h"
#include <chrono>
#include <string>
#include "rtc_client/logging/logger.h"
namespace rtc_client::logging {
namespace {
const char* Name(VideoStage stage) {
  switch (stage) {
    case VideoStage::kSourceOn:
      return "source-on";
    case VideoStage::kSourceOff:
      return "source-off";
    case VideoStage::kFrameReady:
      return "frame-ready";
    case VideoStage::kPresented:
      return "presented";
    case VideoStage::kQtReady:
      return "qt-ready";
    case VideoStage::kRouteBound:
      return "route-bound";
    case VideoStage::kDecodeInput:
      return "decode-input";
    case VideoStage::kDecodeOutput:
      return "decode-output";
    case VideoStage::kDecodeBlocked:
      return "decode-blocked";
    case VideoStage::kDecodeResumed:
      return "decode-resumed";
    case VideoStage::kKeyframeRequested:
      return "keyframe-requested";
  }
  return "unknown";
}
}  // namespace
void EmitVideoStage(VideoStage stage, std::uint64_t generation,
                    std::uint64_t scene, std::uint32_t view,
                    std::string_view mid, std::uint32_t source_id,
                    std::uint32_t rtp_timestamp) noexcept {
  try {
    const auto now = std::chrono::duration_cast<std::chrono::microseconds>(
                         std::chrono::steady_clock::now().time_since_epoch())
                         .count();
    Emit(Level::kInfo, "video.stage",
         {{"state", Name(stage)},
          {"generation", generation},
          {"sequence", scene},
          {"operation", view},
          {"pc", std::string(mid)},
          {"monotonic_us", now},
          {"source_id", source_id},
          {"rtp_timestamp", rtp_timestamp}});
  } catch (...) {
    // Diagnostic allocation failure must never alter the media path.
  }
}
void EmitVideoSelection(std::uint64_t generation, std::uint32_t count,
                        bool same_member) noexcept {
  try {
    Emit(Level::kInfo, "video.selection",
         {{"generation", generation},
          {"count", count},
          {"state", count < 2
                        ? "partial"
                        : same_member ? "same-member" : "distinct-members"}});
  } catch (...) {
    // Diagnostics must not change admission or media ownership.
  }
}
}  // namespace rtc_client::logging
