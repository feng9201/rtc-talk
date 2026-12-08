// Copyright (c) 2026 rtc-rk-win contributors.
/** @file mpp_h264_decoder.cpp
 *  @brief Bounded H.264/NV12 MPP path; reference src/codec/rkmpp_codec in sbdc.
 */
#include "rtc_client/video/mpp_h264_decoder.h"
#include <mpp_buffer.h>
#include <mpp_frame.h>
#include <mpp_packet.h>
#include <rk_mpi.h>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <exception>
#include <string>
#include <thread>
#include <utility>
#include "rtc_client/video/h264_access_unit.h"
namespace rtc_client {
namespace {
constexpr unsigned kPoolFrames = 16;
// Real RK3576 1080p info-change reports 4,317,184 bytes/frame including
// padding/auxiliary storage: sixteen buffers exceed 64 MiB (65.875 MiB).
// The shared VideoBudget still governs total concurrent and retired pools.
constexpr std::uint64_t kMaxPoolBytes = 80ULL * 1024 * 1024;
struct Pool {
  MppBufferGroup group = nullptr;
  std::shared_ptr<const VideoBudget::Reservation> reservation;
  ~Pool() {
    if (group) {
      mpp_buffer_group_put(group);
    }
  }
};
struct BufferOwner {
  // Destruction releases the buffer before the group/budget reservation.
  MppBuffer buffer = nullptr;
  std::shared_ptr<Pool> pool;
  ~BufferOwner() {
    if (buffer) {
      mpp_buffer_put(buffer);
    }
  }
};
struct FrameGuard {
  MppFrame value = nullptr;
  ~FrameGuard() {
    if (value) {
      mpp_frame_deinit(&value);
    }
  }
};
}  // namespace
class MppH264Decoder::Impl final {
 public:
  Impl(std::shared_ptr<VideoBudget> budget, std::uint64_t generation)
      : budget_(std::move(budget)),
        generation_(generation),
        owner_(std::this_thread::get_id()) {}
  ~Impl() {
    if (context_) {
      mpp_destroy(context_);
    }
  }
  bool OnOwner() const { return owner_ == std::this_thread::get_id(); }
  bool Initialize() {
    if ((error_ = mpp_create(&context_, &api_)) != MPP_OK) {
      return false;
    }
    RK_U32 split = 0;
    if ((error_ = api_->control(context_, MPP_DEC_SET_PARSER_SPLIT_MODE,
                                &split)) != MPP_OK ||
        (error_ = mpp_init(context_, MPP_CTX_DEC, MPP_VIDEO_CodingAVC)) !=
            MPP_OK) {
      return false;
    }
    RK_S64 timeout = 0;
    MppFrameFormat format = MPP_FMT_YUV420SP;
    return (error_ = api_->control(context_, MPP_SET_INPUT_TIMEOUT,
                                   &timeout)) == MPP_OK &&
           (error_ = api_->control(context_, MPP_SET_OUTPUT_TIMEOUT,
                                   &timeout)) == MPP_OK &&
           (error_ = api_->control(context_, MPP_DEC_SET_OUTPUT_FORMAT,
                                   &format)) == MPP_OK;
  }
  MppDecodeStatus Put(std::string_view bytes, std::uint32_t timestamp,
                      bool eos) {
    if (!OnOwner() ||
        InspectH264AccessUnit(bytes).error != H264InputError::kNone) {
      return MppDecodeStatus::kInvalid;
    }
    MppPacket packet = nullptr;
    error_ =
        mpp_packet_init(&packet, const_cast<char*>(bytes.data()), bytes.size());
    if (error_ != MPP_OK) {
      return MppDecodeStatus::kDevice;
    }
    mpp_packet_set_pts(packet, static_cast<RK_S64>(timestamp));
    if (eos) {
      mpp_packet_set_eos(packet);
    }
    error_ = api_->decode_put_packet(context_, packet);
    mpp_packet_deinit(&packet);
    if (error_ == MPP_ERR_BUFFER_FULL || error_ == MPP_ERR_TIMEOUT) {
      return MppDecodeStatus::kPending;
    }
    return error_ == MPP_OK ? MppDecodeStatus::kOk : MppDecodeStatus::kDevice;
  }
  MppDecodeStatus ConfigurePool(MppFrame frame) {
    const auto width = mpp_frame_get_width(frame),
               height = mpp_frame_get_height(frame);
    const auto bytes = mpp_frame_get_buf_size(frame);
    if (width == 0 || height == 0 || width > 1920 || height > 1080 ||
        bytes == 0 || bytes > kMaxPoolBytes / kPoolFrames) {
      std::fprintf(stderr,
                   "rtc.mpp.budget dimensions=%ux%u frame_bytes=%zu "
                   "max_pool_bytes=%zu\n",
                   static_cast<unsigned>(width), static_cast<unsigned>(height),
                   static_cast<std::size_t>(bytes),
                   static_cast<std::size_t>(kMaxPoolBytes));
      return MppDecodeStatus::kBudget;
    }
    auto pool = std::make_shared<Pool>();
    static std::atomic<std::uint64_t> sequence{0};
    pool->reservation = budget_->Admit(
        "mpp-pool-" + std::to_string(sequence.fetch_add(1)),
        {width, height, 30, static_cast<std::uint64_t>(bytes) * kPoolFrames});
    if (!pool->reservation) {
      const auto usage = budget_->usage();
      std::fprintf(stderr,
                   "rtc.mpp.budget reservation dimensions=%ux%u "
                   "frame_bytes=%zu streams=%zu bytes=%llu\n",
                   static_cast<unsigned>(width), static_cast<unsigned>(height),
                   static_cast<std::size_t>(bytes), usage.streams,
                   static_cast<unsigned long long>(usage.bytes));
      return MppDecodeStatus::kBudget;
    }
    error_ = mpp_buffer_group_get(&pool->group, MPP_BUFFER_TYPE_DRM,
                                  MPP_BUFFER_INTERNAL, "rtc-rk", __FUNCTION__);
    if (error_ != MPP_OK ||
        (error_ = mpp_buffer_group_limit_config(pool->group, bytes,
                                                kPoolFrames)) != MPP_OK ||
        (error_ = api_->control(context_, MPP_DEC_SET_EXT_BUF_GROUP,
                                pool->group)) != MPP_OK) {
      return MppDecodeStatus::kDevice;
    }
    pool_ = std::move(pool);
    error_ = api_->control(context_, MPP_DEC_SET_INFO_CHANGE_READY, nullptr);
    return error_ == MPP_OK ? MppDecodeStatus::kPending
                            : MppDecodeStatus::kDevice;
  }
  MppDecodedOutput Take() {
    if (!OnOwner()) {
      return {MppDecodeStatus::kInvalid, {}, false};
    }
    FrameGuard frame;
    error_ = api_->decode_get_frame(context_, &frame.value);
    if (error_ == MPP_ERR_TIMEOUT) {
      return {};
    }
    if (error_ != MPP_OK) {
      return {MppDecodeStatus::kDevice, {}, false};
    }
    if (!frame.value) {
      return {};
    }
    if (mpp_frame_get_info_change(frame.value)) {
      return {ConfigurePool(frame.value), {}, false};
    }
    const bool eos = mpp_frame_get_eos(frame.value) != 0;
    if (mpp_frame_get_errinfo(frame.value) ||
        mpp_frame_get_discard(frame.value)) {
      return {MppDecodeStatus::kCorrupt, {}, eos};
    }
    const auto buffer = mpp_frame_get_buffer(frame.value);
    if (!buffer) {
      return {MppDecodeStatus::kPending, {}, eos};
    }
    const auto format = mpp_frame_get_fmt(frame.value);
    if (!pool_ || format != MPP_FMT_YUV420SP ||
        mpp_frame_get_offset_x(frame.value) ||
        mpp_frame_get_offset_y(frame.value)) {
      return {MppDecodeStatus::kFormat, {}, eos};
    }
    FrameDescription description;
    description.fd = mpp_buffer_get_fd(buffer);
    description.width = mpp_frame_get_width(frame.value);
    description.height = mpp_frame_get_height(frame.value);
    description.y_stride = description.uv_stride =
        mpp_frame_get_hor_stride(frame.value);
    description.allocated_y_rows = mpp_frame_get_ver_stride(frame.value);
    description.uv_offset = static_cast<std::uint64_t>(description.y_stride) *
                            description.allocated_y_rows;
    description.allocation_bytes = mpp_buffer_get_size(buffer);
    description.rtp_timestamp =
        static_cast<std::uint32_t>(mpp_frame_get_pts(frame.value));
    description.generation = generation_;
    auto owner = std::make_shared<BufferOwner>();
    owner->pool = pool_;
    error_ = mpp_buffer_inc_ref(buffer);
    if (error_ != MPP_OK) {
      return {MppDecodeStatus::kDevice, {}, eos};
    }
    owner->buffer = buffer;
    auto decoded = DecodedFrame::Create(description, std::move(owner));
    return decoded
               ? MppDecodedOutput{MppDecodeStatus::kOk, std::move(decoded), eos}
               : MppDecodedOutput{MppDecodeStatus::kFormat, {}, eos};
  }
  std::shared_ptr<VideoBudget> budget_;
  const std::uint64_t generation_;
  const std::thread::id owner_;
  MppCtx context_ = nullptr;
  MppApi* api_ = nullptr;
  std::shared_ptr<Pool> pool_;
  MPP_RET error_ = MPP_OK;
};
MppH264Decoder::MppH264Decoder(std::unique_ptr<Impl> impl)
    : impl_(std::move(impl)) {}
MppH264Decoder::~MppH264Decoder() = default;
std::unique_ptr<MppH264Decoder> MppH264Decoder::Open(
    std::shared_ptr<VideoBudget> budget, std::uint64_t generation,
    MppDecodeStatus* error, int* native_error) {
  if (!error) {
    return {};
  }
  if (native_error) {
    *native_error = 0;
  }
  *error = MppDecodeStatus::kInvalid;
  if (!budget || generation == 0) {
    return {};
  }
  auto impl = std::make_unique<Impl>(std::move(budget), generation);
  if (!impl->Initialize()) {
    *error = MppDecodeStatus::kDevice;
    if (native_error) {
      *native_error = impl->error_;
    }
    return {};
  }
  *error = MppDecodeStatus::kOk;
  return std::unique_ptr<MppH264Decoder>(new MppH264Decoder(std::move(impl)));
}
MppDecodeStatus MppH264Decoder::Put(std::string_view bytes,
                                    std::uint32_t timestamp, bool eos) {
  return impl_->Put(bytes, timestamp, eos);
}
MppDecodedOutput MppH264Decoder::Take() {
  try {
    return impl_->Take();
  } catch (const std::exception&) {
    return {MppDecodeStatus::kInternal, {}, false};
  }
}
int MppH264Decoder::native_error() const {
  return impl_->error_;
}
}  // namespace rtc_client
