// Copyright (c) 2026 rtc-rk-win contributors.
/** @file diagnostics.cpp
 *  @brief Explicit diagnostic fields and bounded new-file publication.
 */
#include "rtc_client/frontend/diagnostics.h"
#include <fcntl.h>
#include <unistd.h>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <string>
#include <nlohmann/json.hpp>
#ifndef RTC_DIAGNOSTIC_VERSION
#define RTC_DIAGNOSTIC_VERSION "unknown"
#endif
#ifndef RTC_DIAGNOSTIC_TARGET
#define RTC_DIAGNOSTIC_TARGET "unknown"
#endif
#ifndef RTC_DIAGNOSTIC_QT
#define RTC_DIAGNOSTIC_QT "not-linked"
#endif
#ifndef RTC_DIAGNOSTIC_WEBRTC
#define RTC_DIAGNOSTIC_WEBRTC "not-linked"
#endif
namespace rtc_client::frontend {
namespace {
using Json = nlohmann::json;
class File final {
 public:
  explicit File(int value) : value_(value) {}
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  ~File() {
    if (value_ >= 0)
      close(value_);
  }
  int get() const { return value_; }

 private:
  int value_;
};
}  // namespace
std::string DiagnosticVersion() {
  return std::string("RTC ") + RTC_DIAGNOSTIC_VERSION + " | " +
         RTC_DIAGNOSTIC_TARGET + " | Qt " + RTC_DIAGNOSTIC_QT + " | WebRTC " +
         RTC_DIAGNOSTIC_WEBRTC;
}
std::string BuildDiagnosticReport(const FrontendSnapshot& s) {
  const auto& a = s.statistics;
  const auto& v = s.video;
  const bool valid =
      s.audio.enabled && a.sample_id && a.generation == s.audio.generation;
  const auto available = valid ? a.available : 0u;
  Json audio{{"enabled", s.audio.enabled != 0},
             {"playing", s.audio.playing != 0},
             {"recording", s.audio.recording != 0},
             {"error", s.audio.error},
             {"resources_closed", s.audio.resources_closed != 0},
             {"sample", valid ? a.sample_id : 0},
             {"packets", nullptr},
             {"bytes", nullptr},
             {"lost", nullptr},
             {"jitter_ms", nullptr}};
  if (available & RTC_CLIENT_AUDIO_PACKETS_AVAILABLE)
    audio["packets"] = a.packets;
  if (available & RTC_CLIENT_AUDIO_BYTES_AVAILABLE)
    audio["bytes"] = a.bytes;
  if (available & RTC_CLIENT_AUDIO_LOSS_AVAILABLE)
    audio["lost"] = a.lost;
  if ((available & RTC_CLIENT_AUDIO_JITTER_AVAILABLE) &&
      std::isfinite(a.max_jitter_seconds) && a.max_jitter_seconds >= 0)
    audio["jitter_ms"] = a.max_jitter_seconds * 1000;
  Json video{{"enabled", v.enabled != 0},
             {"closed", v.closed != 0},
             {"scene_error", v.scene_error},
             {"presenter_status", v.presenter_status},
             {"scene_requested", v.requested_revision},
             {"scene_completed", v.completed_revision},
             {"decoder_inputs", v.decoder_inputs},
             {"decoder_outputs", v.decoder_outputs},
             {"decoder_faults", v.decoder_faults},
             {"decoder_error", v.decoder_code},
             {"native_error", v.decoder_native_code},
             {"submitted", v.submitted_frames},
             {"released", v.released_frames},
             {"inbound_streams", nullptr},
             {"inbound_packets", nullptr},
             {"inbound_bytes", nullptr},
             {"routes", Json::array()}};
  if (v.enabled && v.report_received && v.inbound_available) {
    video["inbound_streams"] = v.inbound_streams;
    if (v.inbound_available & 1u)
      video["inbound_packets"] = v.all_packets;
    if (v.inbound_available & 2u)
      video["inbound_bytes"] = v.all_bytes;
  }
  for (std::uint32_t i = 0;
       i < v.route_count && i < RTC_CLIENT_VIDEO_ROUTE_CAPACITY; ++i)
    video["routes"].push_back({{"slot", i},
                               {"source", v.routes[i].source},
                               {"width", v.routes[i].width},
                               {"height", v.routes[i].height}});
  Json report{
      {"schema_version", 1},
      {"build", DiagnosticVersion()},
      {"abi", RTC_CLIENT_ABI_V1},
      {"frontend_generation", s.generation},
      {"frontend_phase", static_cast<int>(s.phase)},
      {"session_phase", static_cast<int>(s.session.phase)},
      {"startup_error", s.startup_error},
      {"session_error", s.session.error},
      {"cleanup_error", s.session.cleanup_error},
      {"transport_closed", s.session.transport_closed},
      {"mode", s.media_mode.actual},
      {"transition_phase", s.media_transition.phase},
      {"transition_error", s.media_transition.error},
      {"recovery_attempt", s.recovery_attempt},
      {"recovery_error", s.recovery_error},
      {"recovery_exhausted", s.recovery_exhausted},
      {"members",
       s.members.ready ? Json(s.members.members.size()) : Json(nullptr)},
      {"audio", std::move(audio)},
      {"video", std::move(video)},
      {"capture",
       {{"configured", s.capture.configured},
        {"recording", s.capture.recording},
        {"error", s.capture.error},
        {"counters_available", s.capture.counters_available},
        {"blocks",
         s.capture.counters_available ? Json(s.capture.blocks) : Json(nullptr)},
        {"samples", s.capture.counters_available ? Json(s.capture.samples)
                                                 : Json(nullptr)},
        {"nonzero_samples", s.capture.counters_available
                                ? Json(s.capture.nonzero_samples)
                                : Json(nullptr)},
        {"peak",
         s.capture.counters_available ? Json(s.capture.peak) : Json(nullptr)},
        {"transmit_enabled", s.capture.transmit_enabled}}}};
  return report.dump(2) + "\n";
}
DiagnosticExportError ExportDiagnosticReport(const std::string& filename,
                                             const std::string& report) {
  if (filename.empty() || filename.size() > 4096 ||
      filename.find('\0') != std::string::npos || report.empty() ||
      report.size() > 65536)
    return DiagnosticExportError::kInvalid;
  const auto split = filename.find_last_of('/');
  const auto directory = split == std::string::npos
                             ? "."
                             : split == 0 ? "/" : filename.substr(0, split);
  const auto name =
      split == std::string::npos ? filename : filename.substr(split + 1);
  if (name.empty() || name == "." || name == "..")
    return DiagnosticExportError::kInvalid;
  File parent(
      open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW));
  if (parent.get() < 0)
    return DiagnosticExportError::kWrite;
  static std::atomic<std::uint64_t> serial{0};
  const auto temporary = ".rtc-diagnostics-" + std::to_string(getpid()) + "-" +
                         std::to_string(serial.fetch_add(1));
  File output(openat(parent.get(), temporary.c_str(),
                     O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                     0600));
  if (output.get() < 0)
    return DiagnosticExportError::kWrite;
  std::size_t written = 0;
  bool valid = true;
  while (written < report.size()) {
    const auto count =
        write(output.get(), report.data() + written, report.size() - written);
    if (count < 0 && errno == EINTR)
      continue;
    if (count <= 0) {
      valid = false;
      break;
    }
    written += static_cast<std::size_t>(count);
  }
  auto result = DiagnosticExportError::kWrite;
  if (valid && fsync(output.get()) == 0) {
    if (linkat(parent.get(), temporary.c_str(), parent.get(), name.c_str(),
               0) == 0)
      result = fsync(parent.get()) == 0 ? DiagnosticExportError::kNone
                                        : DiagnosticExportError::kWrite;
    else if (errno == EEXIST)
      result = DiagnosticExportError::kExists;
  }
  unlinkat(parent.get(), temporary.c_str(), 0);
  return result;
}
}  // namespace rtc_client::frontend
