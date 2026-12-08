// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file transport.h
 * @brief Verified WS/WSS transport configuration and connection callbacks.
 */

#ifndef RTC_RK_CLIENT_SIGNALING_TRANSPORT_H_
#define RTC_RK_CLIENT_SIGNALING_TRANSPORT_H_
#include <chrono>
#include <functional>
#include <memory>
#include <string>

#include <asio/io_context.hpp>

namespace rtc_client {
struct TransportOptions {
  std::string url;
  bool development_allow_ws{false};
  std::string ca_file;  // Empty => platform trust store. No verify-off option.
  std::chrono::milliseconds connect_timeout{8000};
};
enum class TransportError {
  kClosed,
  kConfiguration,
  kNetwork,
  kTls,
  kProtocol,
  kTimeout,
  kUnauthorized,
  kForbidden
};
struct TransportClose {
  TransportError error{TransportError::kClosed};
  unsigned http_status{}, close_code{};
};
struct TransportCallbacks {
  std::function<void()> opened;
  std::function<void(std::string)> message;
  std::function<void(TransportClose)> closed;
};

// Control-executor confined. The owner MUST keep Transport alive until its
// io_context runner has stopped/joined. Callbacks cannot destroy the transport.
// One stable endpoint instance is reused across connection generations.
class WsTransport final {
 public:
  explicit WsTransport(asio::io_context&);
  ~WsTransport();
  WsTransport(const WsTransport&) = delete;
  WsTransport& operator=(const WsTransport&) = delete;
  WsTransport(WsTransport&&) = delete;
  WsTransport& operator=(WsTransport&&) = delete;
  static bool ValidOptions(const TransportOptions&) noexcept;
  bool Connect(TransportOptions, std::string bearer_token, TransportCallbacks);
  bool Send(const std::string&);
  void Close();
  bool is_open() const noexcept;

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_SIGNALING_TRANSPORT_H_
