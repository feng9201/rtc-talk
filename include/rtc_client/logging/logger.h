// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file logger.h
 * @brief Process-owned logging lifetime and redacted structured events.
 */

#ifndef RTC_RK_CLIENT_LOGGING_LOGGER_H_
#define RTC_RK_CLIENT_LOGGING_LOGGER_H_
#include <string>
#include <string_view>

#include "rtc_client/protocol/message.h"

namespace rtc_client::logging {
enum class Level { kDebug, kInfo, kWarning, kError };
// Application owns the logging lifetime; all SDK/render workers must stop
// before the last Runtime is destroyed. Never invoke from realtime audio
// callbacks.
class Runtime final {
 public:
  explicit Runtime(const std::string& file, bool debug = false) noexcept;
  ~Runtime();
  Runtime(const Runtime&) = delete;
  Runtime& operator=(const Runtime&) = delete;
  Runtime(Runtime&&) = delete;
  Runtime& operator=(Runtime&&) = delete;
  bool healthy() const noexcept;
};
protocol::Json AllowedFields(const protocol::Json&);
void Emit(Level, std::string_view event,
          const protocol::Json& fields = protocol::Json::object()) noexcept;
}  // namespace rtc_client::logging

#endif  // RTC_RK_CLIENT_LOGGING_LOGGER_H_
