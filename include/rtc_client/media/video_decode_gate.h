// Copyright (c) 2026 rtc-rk-win contributors.
/** @file video_decode_gate.h
 *  @brief Global decode drain barrier; audio transport remains independent.
 */
#ifndef RTC_RK_CLIENT_MEDIA_VIDEO_DECODE_GATE_H_
#define RTC_RK_CLIENT_MEDIA_VIDEO_DECODE_GATE_H_
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>
#include <vector>
namespace rtc_client::media {
class VideoDecodeGate final {
 public:
  struct Lease {
    std::atomic<bool> drained{true};
    std::atomic<unsigned> stage{0};
    std::atomic<std::uint64_t> path{0};
  };
  std::shared_ptr<Lease> Register() {
    std::lock_guard<std::mutex> lock(mutex_);
    leases_.erase(
        std::remove_if(leases_.begin(), leases_.end(),
                       [](const auto& lease) { return lease.expired(); }),
        leases_.end());
    if (leases_.size() >= 16) {
      return {};
    }
    auto lease = std::make_shared<Lease>();
    leases_.push_back(lease);
    return lease;
  }
  bool Bind(std::uint64_t path, const std::vector<std::uint32_t>& sources) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (path == 0 || sources.size() > 32 ||
        (paths_.count(path) == 0 && paths_.size() >= 2)) {
      return false;
    }
    for (const auto& entry : paths_) {
      if (entry.first == path) {
        continue;
      }
      for (const auto source : sources) {
        if (entry.second.count(source) != 0) {
          return false;
        }
      }
    }
    paths_[path] = std::set<std::uint32_t>(sources.begin(), sources.end());
    return true;
  }
  void Unbind(std::uint64_t path) {
    std::lock_guard<std::mutex> lock(mutex_);
    paths_.erase(path);
  }
  bool Select(std::uint64_t path) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (active_ != 0 && active_ != path && !DrainedLocked()) {
      return false;
    }
    active_ = path;
    return true;
  }
  bool Route(const std::shared_ptr<Lease>& lease, std::uint32_t source) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!lease) {
      return false;
    }
    if (active_ == 0) {
      return !paused_;
    }  // Standalone decoder tests have no path host.
    std::uint64_t path = 0;
    for (const auto& entry : paths_) {
      if ((source == 0 && paths_.size() == 1) ||
          entry.second.count(source) != 0) {
        path = entry.first;
        break;
      }
    }
    if (path == 0 || (lease->path.load() != 0 && lease->path.load() != path)) {
      return false;
    }
    lease->path.store(path);
    return !paused_ && path == active_;
  }
  bool Allowed(const std::shared_ptr<Lease>& lease) const {
    std::lock_guard<std::mutex> lock(mutex_);
    return lease && !paused_ && (active_ == 0 || lease->path.load() == active_);
  }
  bool Enter(const std::shared_ptr<Lease>& lease) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (paused_ || !lease || (active_ != 0 && lease->path.load() != active_)) {
      return false;
    }
    lease->drained.store(false);
    return true;
  }
  void Pause() {
    std::lock_guard<std::mutex> lock(mutex_);
    paused_ = true;
  }
  void Resume() {
    std::lock_guard<std::mutex> lock(mutex_);
    paused_ = false;
  }
  bool paused() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return paused_;
  }
  std::vector<std::pair<std::uint64_t, unsigned>> Pending() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<std::pair<std::uint64_t, unsigned>> result;
    for (const auto& weak : leases_) {
      if (auto lease = weak.lock(); lease && !lease->drained.load()) {
        result.emplace_back(lease->path.load(), lease->stage.load());
      }
    }
    return result;
  }
  bool drained() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return DrainedLocked();
  }

 private:
  bool DrainedLocked() const {
    for (const auto& weak : leases_) {
      if (auto lease = weak.lock(); lease && !lease->drained.load()) {
        return false;
      }
    }
    return true;
  }

  mutable std::mutex mutex_;
  std::uint64_t active_ = 0;
  std::map<std::uint64_t, std::set<std::uint32_t>> paths_;
  bool paused_ = false;
  std::vector<std::weak_ptr<Lease>> leases_;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_VIDEO_DECODE_GATE_H_
