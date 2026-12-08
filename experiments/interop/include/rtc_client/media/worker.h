// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file worker.h
 * @brief Bounded single-thread audio worker for diagnostic experiments.
 */

#ifndef RTC_RK_CLIENT_INTEROP_MEDIA_WORKER_H_
#define RTC_RK_CLIENT_INTEROP_MEDIA_WORKER_H_

#include <cstddef>
#include <functional>
#include <memory>

#include <asio/any_io_executor.hpp>
#include <asio/thread_pool.hpp>

#include "rtc_client/domain/microphone_gate.h"
#include "rtc_client/media/audio.h"

namespace rtc_client::media {

/**
 * Bounded diagnostic worker. Submit on the control executor only.
 * Stop closes the capture gate immediately and cancels queued work. Backend
 * destruction happens on its owner thread; destruction joins, never detaches.
 */
class AudioWorker final {
 public:
  using Done = std::function<void(Result)>;
  using Job = std::function<Result(Audio&)>;

  /** Invalid dependencies/capacity or thread creation failure return nullptr.
   */
  static std::unique_ptr<AudioWorker> Create(
      asio::any_io_executor control, std::shared_ptr<MicrophoneGate> gate,
      Audio::Event event, AudioFactory factory, std::size_t capacity = 8);
  ~AudioWorker();
  AudioWorker(const AudioWorker&) = delete;
  AudioWorker& operator=(const AudioWorker&) = delete;
  AudioWorker(AudioWorker&&) = delete;
  AudioWorker& operator=(AudioWorker&&) = delete;

  bool Initialize(AudioOptions, Json ice, Done);
  bool Submit(Job, Done);
  void Stop() noexcept;

 private:
  // Opaque project-owned state keeps Asio and threading details out of callers.
  struct State;
  AudioWorker(asio::any_io_executor control,
              std::shared_ptr<MicrophoneGate> gate, Audio::Event event,
              AudioFactory factory, std::size_t capacity);
  bool Enqueue(std::function<Result(State&)> work, Done done);

  std::shared_ptr<State> state_;  // Shared only with posted jobs/events.
  asio::thread_pool pool_{1};     // Owns the backend's single worker thread.
};
}  // namespace rtc_client::media

#endif  // RTC_RK_CLIENT_INTEROP_MEDIA_WORKER_H_
