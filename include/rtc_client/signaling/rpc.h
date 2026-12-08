// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file rpc.h
 * @brief Control-executor RPC requests, duplicate suppression and deadlines.
 */

#ifndef RTC_RK_CLIENT_SIGNALING_RPC_H_
#define RTC_RK_CLIENT_SIGNALING_RPC_H_
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>

#include "rtc_client/protocol/message.h"

namespace rtc_client {
struct RpcResult {
  bool ok{};
  int code{};
  protocol::Json data = protocol::Json::object();
};
struct ServerRequest {
  std::uint64_t generation{}, serial{};
  std::string id, method;
  protocol::Json data;
};

// All calls confined to the control executor. Message bodies remain INTERNAL:
// callbacks must never dump SDP/ICE/auth data into UI events or logs.
class RpcPeer final {
 public:
  using Time = std::chrono::steady_clock::time_point;
  using Send = std::function<bool(const std::string&)>;
  using Done = std::function<void(RpcResult)>;
  using RequestHandler = std::function<void(const ServerRequest&)>;
  using NotificationHandler = std::function<void(const protocol::Message&)>;
  explicit RpcPeer(Send send, std::size_t capacity = 64);
  RpcPeer(const RpcPeer&) = delete;
  RpcPeer& operator=(const RpcPeer&) = delete;
  RpcPeer(RpcPeer&&) = delete;
  RpcPeer& operator=(RpcPeer&&) = delete;
  void SetHandlers(RequestHandler, NotificationHandler);
  std::string Begin(
      std::string method, const protocol::Json&, Done, Time now,
      std::chrono::milliseconds timeout = std::chrono::seconds(10));
  void Receive(const protocol::Message&, Time now);
  bool Respond(const ServerRequest&, const RpcResult&, Time now);
  void Tick(Time now);
  void Reset(std::uint64_t generation);
  void Close();
  std::size_t pending() const noexcept { return outgoing_.size(); }

 private:
  struct Outgoing {
    std::string method;
    Time started, deadline;
    Done done;
  };
  struct Incoming {
    ServerRequest request;
    Time deadline;
  };
  bool SendWire(const std::string&) noexcept;
  void Invoke(Done, RpcResult) noexcept;
  void CancelOutgoing(int code);
  void Remember(std::string id, std::string response);
  Send send_;
  const std::size_t capacity_;
  std::uint64_t generation_{1}, sequence_{}, serial_{}, transition_{};
  bool closed_{false};
  std::map<std::string, Outgoing> outgoing_;
  std::map<std::string, Incoming> incoming_;
  std::map<std::string, std::string> answered_;
  std::deque<std::string> answer_order_;
  RequestHandler request_handler_;
  NotificationHandler notification_handler_;
};
}  // namespace rtc_client

#endif  // RTC_RK_CLIENT_SIGNALING_RPC_H_
