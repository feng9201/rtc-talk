// Copyright (c) 2026 rtc-rk-win contributors.
/** @file mpp_h264_decoder.h
 *  @brief Owner-thread MPP H.264 adapter with retained DMA-BUF pool leases.
 */
#ifndef RTC_RK_CLIENT_VIDEO_MPP_H264_DECODER_H_
#define RTC_RK_CLIENT_VIDEO_MPP_H264_DECODER_H_
#include <cstdint>
#include <memory>
#include <string_view>
#include "rtc_client/video/budget.h"
#include "rtc_client/video/frame.h"
namespace rtc_client {
enum class MppDecodeStatus {
  kOk,
  kPending,
  kInvalid,
  kDevice,
  kFormat,
  kBudget,
  kCorrupt,
  kInternal
};
struct MppDecodedOutput {
  MppDecodeStatus status = MppDecodeStatus::kPending;
  std::shared_ptr<const DecodedFrame> frame;
  bool eos = false;
};
/** Put/Take/destruction must remain on the creating media thread, never Qt.
 * Returned frames retain MppBuffer references and their pool independently of
 * the decoder context. Consumers must retain them through compositor release.
 * Methods are nonblocking packet/poll operations, not a realtime audio API.
 */
class MppH264Decoder final {
 public:
  static std::unique_ptr<MppH264Decoder> Open(
      std::shared_ptr<VideoBudget> budget, std::uint64_t generation,
      MppDecodeStatus* error, int* native_error = nullptr);
  ~MppH264Decoder();
  MppH264Decoder(const MppH264Decoder&) = delete;
  MppH264Decoder& operator=(const MppH264Decoder&) = delete;
  MppDecodeStatus Put(std::string_view annex_b, std::uint32_t rtp_timestamp,
                      bool eos = false);
  MppDecodedOutput Take();
  int native_error() const;

 private:
  class Impl;
  explicit MppH264Decoder(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client
#endif  // RTC_RK_CLIENT_VIDEO_MPP_H264_DECODER_H_
