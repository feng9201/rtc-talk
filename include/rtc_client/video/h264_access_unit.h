// Copyright (c) 2026 rtc-rk-win contributors.
/** @file h264_access_unit.h
 *  @brief Bounded Annex-B validation after WebRTC RTP reassembly, before MPP.
 */
#ifndef RTC_RK_CLIENT_VIDEO_H264_ACCESS_UNIT_H_
#define RTC_RK_CLIENT_VIDEO_H264_ACCESS_UNIT_H_
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>
namespace rtc_client {
inline constexpr std::size_t kMaxH264AccessUnitBytes = 4 * 1024 * 1024;
inline constexpr std::size_t kMaxH264Nalus = 128;
enum class H264InputError {
  kNone,
  kEmpty,
  kTooLarge,
  kPrefix,
  kNal,
  kUnsupported,
  kCapacity
};
struct H264NalRange {
  std::uint32_t offset = 0;  // Payload header position in the caller's bytes.
  std::uint32_t size =
      0;  // Includes NAL header, excludes prefix/trailing zeros.
  std::uint8_t type = 0;
};
struct H264AccessUnit {
  H264InputError error = H264InputError::kNone;
  std::array<H264NalRange, kMaxH264Nalus> nals{};
  std::size_t count = 0;
  bool has_vcl = false;
  bool has_idr = false;
  bool has_sps = false;
  bool has_pps = false;
};
/** Structural inspection only, not full SPS/slice validation. Never logs bytes.
 * Expects one complete access unit supplied by WebRTC; does not parse RTP or
 * infer frame boundaries. AVCC and RTP STAP/FU payloads are not accepted.
 * Ranges borrow the caller's bytes; invalid input returns no partial ranges.
 */
H264AccessUnit InspectH264AccessUnit(std::string_view bytes) noexcept;
}  // namespace rtc_client
#endif  // RTC_RK_CLIENT_VIDEO_H264_ACCESS_UNIT_H_
