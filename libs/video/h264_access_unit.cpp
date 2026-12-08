// Copyright (c) 2026 rtc-rk-win contributors.
/** @file h264_access_unit.cpp
 *  @brief Linear, allocation-free Annex-B boundary and NAL-type validation.
 */
#include "rtc_client/video/h264_access_unit.h"
namespace rtc_client {
namespace {
struct Prefix {
  std::size_t offset, size;
};
Prefix FindPrefix(std::string_view bytes, std::size_t start) noexcept {
  for (auto at = start; at + 3 <= bytes.size(); ++at) {
    if (bytes[at] != 0 || bytes[at + 1] != 0) {
      continue;
    }
    if (bytes[at + 2] == 1) {
      return {at, 3};
    }
    if (at + 4 <= bytes.size() && bytes[at + 2] == 0 && bytes[at + 3] == 1) {
      return {at, 4};
    }
  }
  return {bytes.size(), 0};
}
H264AccessUnit Failed(H264InputError error) noexcept {
  H264AccessUnit result;
  result.error = error;
  return result;
}
}  // namespace
H264AccessUnit InspectH264AccessUnit(std::string_view bytes) noexcept {
  if (bytes.empty()) {
    return Failed(H264InputError::kEmpty);
  }
  if (bytes.size() > kMaxH264AccessUnitBytes) {
    return Failed(H264InputError::kTooLarge);
  }
  auto prefix = FindPrefix(bytes, 0);
  if (!prefix.size) {
    return Failed(H264InputError::kPrefix);
  }
  for (std::size_t at = 0; at < prefix.offset; ++at) {
    if (bytes[at] != 0) {
      return Failed(H264InputError::kPrefix);
    }
  }
  H264AccessUnit result;
  while (prefix.size) {
    const auto start = prefix.offset + prefix.size;
    const auto next = FindPrefix(bytes, start);
    auto end = next.offset;
    while (end > start && bytes[end - 1] == 0) {
      --end;
    }
    if (end <= start) {
      return Failed(H264InputError::kNal);
    }
    const auto header = static_cast<std::uint8_t>(bytes[start]);
    const auto type = static_cast<std::uint8_t>(header & 31);
    if ((header & 128) || type == 0) {
      return Failed(H264InputError::kNal);
    }
    // Non-interleaved, ordinary AVC; SVC/MVC and partitioned slices
    // unsupported.
    if (!(type == 1 || type == 5 || (type >= 6 && type <= 12))) {
      return Failed(H264InputError::kUnsupported);
    }
    if ((type == 1 || type == 5 || type == 6 || type == 7 || type == 8 ||
         type == 9) &&
        end - start < 2) {
      return Failed(H264InputError::kNal);
    }
    if (result.count == result.nals.size()) {
      return Failed(H264InputError::kCapacity);
    }
    result.nals[result.count++] = {static_cast<std::uint32_t>(start),
                                   static_cast<std::uint32_t>(end - start),
                                   type};
    result.has_vcl = result.has_vcl || type == 1 || type == 5;
    result.has_idr = result.has_idr || type == 5;
    result.has_sps = result.has_sps || type == 7;
    result.has_pps = result.has_pps || type == 8;
    prefix = next;
  }
  return result;
}
}  // namespace rtc_client
