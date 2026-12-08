// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file budget.h
 * @brief Video resource limits and shared admission reservations.
 */

#ifndef RTC_RK_CLIENT_VIDEO_BUDGET_H_
#define RTC_RK_CLIENT_VIDEO_BUDGET_H_

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace rtc_client {

struct VideoLimits {
  std::uint32_t width{1920}, height{1080}, fps{30};
  std::size_t streams{1};
  std::uint64_t pixels_per_second{1920ULL * 1080 * 30};
  std::uint64_t bytes{64ULL * 1024 * 1024};
};
struct VideoDemand {
  std::uint32_t width{}, height{}, fps{};
  std::uint64_t pool_bytes{};  // Actual MPP allocation including DPB/inflight.
};
struct VideoUsage {
  std::size_t streams{};
  std::uint64_t pixels_per_second{}, bytes{};
};

/** Thread-safe admission controller; reservations retain accounting state. */
class VideoBudget final {
  struct State;

 public:
  class Reservation final {
   public:
    ~Reservation();
    Reservation(const Reservation&) = delete;
    Reservation& operator=(const Reservation&) = delete;
    Reservation(Reservation&&) = delete;
    Reservation& operator=(Reservation&&) = delete;

   private:
    friend class VideoBudget;
    Reservation(std::shared_ptr<State>, std::string, std::uint64_t,
                std::uint64_t);
    std::shared_ptr<State> state_;
    std::string key_;
    std::uint64_t pixels_, bytes_;
    bool active_{false};
  };

  explicit VideoBudget(VideoLimits limits = {});
  VideoBudget(const VideoBudget&) = delete;
  VideoBudget& operator=(const VideoBudget&) = delete;
  VideoBudget(VideoBudget&&) = delete;
  VideoBudget& operator=(VideoBudget&&) = delete;
  // The lease (and its budget) outlives the admission controller if necessary.
  // A resolution change must reserve a new pool before releasing the old one.
  std::shared_ptr<const Reservation> Admit(std::string key, VideoDemand demand);
  VideoUsage usage() const;

 private:
  std::shared_ptr<State> state_;
};

}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_VIDEO_BUDGET_H_
