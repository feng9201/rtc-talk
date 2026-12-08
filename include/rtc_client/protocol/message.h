// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file message.h
 * @brief Bounded talk.v1 envelope values and non-throwing validation results.
 */

#ifndef RTC_RK_CLIENT_PROTOCOL_MESSAGE_H_
#define RTC_RK_CLIENT_PROTOCOL_MESSAGE_H_
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace rtc_client::protocol {
using Json = nlohmann::json;
inline constexpr std::size_t kMaxMessageBytes = 256 * 1024;
enum class Kind { kRequest, kResponse, kNotification };
struct Message {
  Kind kind;
  std::string id, method;
  bool ok{false};
  Json data = Json::object();
  int error_code{};
};
bool ValidMethod(std::string_view) noexcept;
/** Returns nullopt for invalid input, without exposing payloads in diagnostics.
 */
std::optional<Message> Decode(std::string_view);
/** Encoders return an empty string on contract violations. */
std::string Request(std::string id, std::string method, const Json& data);
std::string Success(std::string id, const Json& data);
std::string Failure(std::string id, int code);
std::string Notification(std::string method, const Json& data);
}  // namespace rtc_client::protocol

#endif  // RTC_RK_CLIENT_PROTOCOL_MESSAGE_H_
