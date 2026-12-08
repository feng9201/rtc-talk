// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file logger.cpp
 * @brief Log ownership, safe path creation and event-field allowlists.
 */

#include "rtc_client/logging/logger.h"

#include <sys/stat.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

#include <rtc_log_adapter.h>

#include "rtc_client/protocol/message.h"

namespace rtc_client::logging {
namespace {
/** Synchronizes logger owners; no non-trivial static destructor ordering. */
struct LoggingState {
  std::mutex mutex;
  unsigned users = 0;
  bool initialized = false;
};

LoggingState& SharedState() {
  // The process owns this singleton. Keep it alive through DSO finalization;
  // Runtime still explicitly drains/releases the SDK when its last owner exits.
  static LoggingState* const kState = new LoggingState;
  return *kState;
}

constexpr std::array<std::string_view, 26> kNumericFields = {
    "generation",   "operation",  "sequence",  "code",         "http_status",
    "close_code",   "elapsed_ms", "pending",   "bytes",        "retry",
    "count",        "dropped",    "ok",        "cleanup_code", "native_code",
    "channels",     "playing",    "recording", "packets",      "lost",
    "streams",      "jitter_ms",  "available", "monotonic_us", "source_id",
    "rtp_timestamp"};
constexpr std::array<std::string_view, 4> kLabelFields = {"method", "state",
                                                          "pc", "reason"};

bool EnsureParentDirectories(const std::string& file) {
  if (file.empty() || file.back() == '/' ||
      file.find('\0') != std::string::npos) {
    return false;
  }
  for (std::size_t end = file.find('/', 1); end != std::string::npos;
       end = file.find('/', end + 1)) {
    const std::string parent = file.substr(0, end);
    if (mkdir(parent.c_str(), 0700) != 0 && errno != EEXIST) {
      return false;
    }
    struct stat status {};
    if (lstat(parent.c_str(), &status) != 0 || !S_ISDIR(status.st_mode)) {
      return false;
    }
  }
  return true;
}

std::uint32_t Convert(Level level) {
  switch (level) {
    case Level::kDebug:
      return RTC_LOG_DEBUG;
    case Level::kWarning:
      return RTC_LOG_WARN;
    case Level::kError:
      return RTC_LOG_ERROR;
    default:
      return RTC_LOG_INFO;
  }
}

bool IsLabel(std::string_view text) {
  if (text.empty() || text.size() > 128) {
    return false;
  }
  for (unsigned char character : text) {
    if (!((character >= 'a' && character <= 'z') ||
          (character >= 'A' && character <= 'Z') ||
          (character >= '0' && character <= '9') || character == '.' ||
          character == '_' || character == '-')) {
      return false;
    }
  }
  // Only fixed enum/method labels; JWT-like labels are never accepted.
  return std::count(text.begin(), text.end(), '.') < 2;
}
}  // namespace

protocol::Json AllowedFields(const protocol::Json& fields) {
  protocol::Json result = protocol::Json::object();
  if (!fields.is_object()) {
    return result;
  }
  for (auto it = fields.begin(); it != fields.end(); ++it) {
    if (std::find(kNumericFields.begin(), kNumericFields.end(), it.key()) !=
            kNumericFields.end() &&
        (it.value().is_number() || it.value().is_boolean())) {
      result[it.key()] = it.value();
    } else if (std::find(kLabelFields.begin(), kLabelFields.end(), it.key()) !=
                   kLabelFields.end() &&
               it.value().is_string()) {
      std::string text = it.value().get<std::string>();
      if (IsLabel(text)) {
        result[it.key()] = std::move(text);
      }
    }
  }
  return result;
}

Runtime::Runtime(const std::string& file, bool debug) noexcept {
  LoggingState& state = SharedState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (state.users++ != 0) {
    return;
  }
  try {
    if (EnsureParentDirectories(file)) {
      rtc_log_options config{};
      config.struct_size = sizeof(config);
      config.abi_version = RTC_LOG_ABI_VERSION;
      config.file_path = file.c_str();
      config.max_file_bytes = 2 * 1024 * 1024;
      config.rotated_files = 4;
      config.level = debug ? RTC_LOG_DEBUG : RTC_LOG_INFO;
      config.queue_size = 2048;
      state.initialized = rtc_log_init(&config) == RTC_LOG_OK;
    }
  } catch (...) {
    // A final boundary for dependency/allocation failures, not business flow.
    state.initialized = false;
  }
  if (!state.initialized) {
    std::fputs("rtc-rk: file logging unavailable\n", stderr);
  }
}

Runtime::~Runtime() {
  LoggingState& state = SharedState();
  std::lock_guard<std::mutex> lock(state.mutex);
  if (--state.users == 0 && state.initialized) {
    rtc_log_shutdown();
    state.initialized = false;
  }
}

bool Runtime::healthy() const noexcept {
  LoggingState& state = SharedState();
  std::lock_guard<std::mutex> lock(state.mutex);
  return state.initialized;
}

void Emit(Level level, std::string_view event,
          const protocol::Json& fields) noexcept {
  try {
    if (!IsLabel(event)) {
      return;
    }
    const std::string line =
        protocol::Json({{"event", event}, {"fields", AllowedFields(fields)}})
            .dump();
    std::lock_guard<std::mutex> lock(SharedState().mutex);
    // Runtime is owned by the composition root; the shared C SDK owns
    // readiness.
    (void)rtc_log_write(Convert(level), line.data(), line.size());
  } catch (...) {
    // Never propagate JSON/dependency failures across a diagnostic boundary.
  }
}
}  // namespace rtc_client::logging
