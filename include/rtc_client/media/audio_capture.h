// Copyright (c) 2026 rtc-rk-win contributors.
/** @file audio_capture.h
 *  @brief Explicit physical format and fixed 10ms normalized capture blocks.
 */
#ifndef RTC_RK_CLIENT_MEDIA_AUDIO_CAPTURE_H_
#define RTC_RK_CLIENT_MEDIA_AUDIO_CAPTURE_H_
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
namespace rtc_client::media {
enum class CaptureError {
  kNone,
  kInvalidArgument,
  kDevice,
  kFormat,
  kConversion
};
struct CaptureSnapshot {
  CaptureError error = CaptureError::kNone;
  bool running = false;
  bool configured = false;
  bool counters_available = false;
  std::uint64_t blocks = 0, samples = 0, nonzero_samples = 0;
  std::uint32_t peak = 0;
};
// Runs on miniaudio's capture thread. No device lifecycle calls, IO, allocation
// or exceptions. PCM is exactly 480 mono S16 samples, valid only in this call.
using CaptureCallback = void (*)(void*, const std::int16_t*,
                                 std::size_t) noexcept;
class AudioCapture final {
 public:
  static std::unique_ptr<AudioCapture> Create(const std::string& alsa_identity,
                                              CaptureCallback callback,
                                              void* context,
                                              CaptureError* error);
  ~AudioCapture();
  AudioCapture(const AudioCapture&) = delete;
  AudioCapture& operator=(const AudioCapture&) = delete;
  bool Start();
  void Stop();  // Owner only; returns after callbacks quiesce.
  CaptureSnapshot snapshot() const;

 private:
  class Impl;
  explicit AudioCapture(std::unique_ptr<Impl> impl);
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client::media
#endif  // RTC_RK_CLIENT_MEDIA_AUDIO_CAPTURE_H_
