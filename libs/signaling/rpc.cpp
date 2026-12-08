// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file rpc.cpp
 * @brief RPC admission, response correlation, cancellation and timeout
 * handling.
 */

#include "rtc_client/signaling/rpc.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "rtc_client/logging/logger.h"

namespace rtc_client {
namespace {
RpcResult Error(int code) {
  return {false, code, protocol::Json::object()};
}
}  // namespace
RpcPeer::RpcPeer(Send send, std::size_t capacity)
    : send_(std::move(send)), capacity_(capacity) {}
void RpcPeer::SetHandlers(RequestHandler request,
                          NotificationHandler notification) {
  request_handler_ = std::move(request);
  notification_handler_ = std::move(notification);
}
bool RpcPeer::SendWire(const std::string& text) noexcept {
  try {
    return send_ && send_(text);
  } catch (...) {
    return false;
  }
}
void RpcPeer::Invoke(Done done, RpcResult result) noexcept {
  try {
    if (done) {
      done(std::move(result));
    }
  } catch (...) {
    logging::Emit(logging::Level::kError, "rpc.callback_failed");
  }
}
std::string RpcPeer::Begin(std::string method, const protocol::Json& data,
                           Done done, Time now,
                           std::chrono::milliseconds timeout) {
  if (closed_ || outgoing_.size() >= capacity_ || !done ||
      timeout.count() <= 0 || timeout > std::chrono::seconds(60) ||
      sequence_ == std::numeric_limits<std::uint64_t>::max()) {
    return {};
  }
  const auto id =
      "c-" + std::to_string(generation_) + "-" + std::to_string(++sequence_);
  const auto wire =
      protocol::Request(id, method, data);  // Invalid => NOT accepted.
  if (wire.empty()) {
    return {};
  }
  logging::Emit(logging::Level::kInfo, "rpc.request",
                {{"generation", generation_},
                 {"operation", sequence_},
                 {"method", method},
                 {"pending", outgoing_.size() + 1}});
  outgoing_.emplace(
      id, Outgoing{std::move(method), now, now + timeout, std::move(done)});
  if (!SendWire(wire)) {
    auto it = outgoing_.find(id);
    // send port may deliver a response synchronously in a test or adapter.
    if (it != outgoing_.end()) {
      auto callback = std::move(it->second.done);
      outgoing_.erase(it);
      Invoke(std::move(callback), Error(480));
    }
  }
  return id;
}
void RpcPeer::Remember(std::string id, std::string response) {
  if (answered_.size() >= capacity_ && !answer_order_.empty()) {
    answered_.erase(answer_order_.front());
    answer_order_.pop_front();
  }
  answer_order_.push_back(id);
  answered_.emplace(std::move(id), std::move(response));
}
void RpcPeer::Receive(const protocol::Message& message, Time now) {
  if (closed_) {
    return;
  }
  if (message.kind == protocol::Kind::kResponse) {
    auto it = outgoing_.find(message.id);
    if (it == outgoing_.end()) {
      return;
    }
    auto callback = std::move(it->second.done);
    const bool expired = now >= it->second.deadline;
    logging::Emit(
        logging::Level::kInfo, "rpc.response",
        {{"generation", generation_},
         {"method", it->second.method},
         {"ok", message.ok && !expired},
         {"code", expired ? 504 : message.error_code},
         {"elapsed_ms", std::chrono::duration_cast<std::chrono::milliseconds>(
                            now - it->second.started)
                            .count()}});
    outgoing_.erase(it);
    Invoke(std::move(callback),
           expired ? Error(504)
                   : RpcResult{message.ok, message.error_code, message.data});
  } else if (message.kind == protocol::Kind::kNotification) {
    try {
      if (notification_handler_) {
        notification_handler_(message);
      }
    } catch (...) {
      logging::Emit(logging::Level::kError, "rpc.notification_failed");
    }
  } else {
    if (auto old = answered_.find(message.id); old != answered_.end()) {
      SendWire(old->second);
      return;
    }
    if (incoming_.count(message.id)) {
      return;  // A duplicate never runs the handler twice.
    }
    if (incoming_.size() >= capacity_) {
      SendWire(protocol::Failure(message.id, 429));
      return;
    }
    if (serial_ == std::numeric_limits<std::uint64_t>::max()) {
      Close();
      return;
    }
    ServerRequest request{generation_, ++serial_, message.id, message.method,
                          message.data};
    incoming_.emplace(message.id,
                      Incoming{request, now + std::chrono::seconds(15)});
    try {
      if (request_handler_) {
        request_handler_(request);
      } else {
        Respond(request, Error(501), now);
      }
    } catch (...) {
      Respond(request, Error(500), now);
    }
  }
}
bool RpcPeer::Respond(const ServerRequest& request, const RpcResult& result,
                      Time now) {
  if (closed_ || request.generation != generation_) {
    return false;
  }
  auto it = incoming_.find(request.id);
  if (it == incoming_.end() || it->second.request.serial != request.serial) {
    return false;
  }
  const auto wire = now >= it->second.deadline
                        ? protocol::Failure(request.id, 504)
                        : result.ok
                              ? protocol::Success(request.id, result.data)
                              : protocol::Failure(request.id, result.code);
  if (wire.empty()) {
    return false;
  }
  incoming_.erase(it);
  Remember(request.id, wire);
  return SendWire(wire);
}
void RpcPeer::Tick(Time now) {
  std::vector<std::pair<Done, RpcResult>> results;
  for (auto it = outgoing_.begin(); it != outgoing_.end();) {
    if (it->second.deadline <= now) {
      logging::Emit(logging::Level::kWarning, "rpc.timeout",
                    {{"generation", generation_},
                     {"method", it->second.method},
                     {"code", 504}});
      results.emplace_back(std::move(it->second.done), Error(504));
      it = outgoing_.erase(it);
    } else {
      ++it;
    }
  }
  std::vector<ServerRequest> expired;
  for (const auto& entry : incoming_) {
    if (entry.second.deadline <= now) {
      expired.push_back(entry.second.request);
    }
  }
  for (const auto& request : expired) {
    Respond(request, Error(504), now);
  }
  for (auto& result : results) {
    Invoke(std::move(result.first), std::move(result.second));
  }
}
void RpcPeer::CancelOutgoing(int code) {
  auto old = std::move(outgoing_);
  outgoing_.clear();
  for (auto& entry : old) {
    Invoke(std::move(entry.second.done), Error(code));
  }
}
void RpcPeer::Reset(std::uint64_t generation) {
  if (generation <= generation_) {
    return;
  }
  const auto transition = ++transition_;
  generation_ = generation;
  closed_ =
      true;  // A cancelled callback cannot enqueue into the new connection.
  incoming_.clear();
  answered_.clear();
  answer_order_.clear();
  CancelOutgoing(487);
  if (transition == transition_) {
    closed_ = false;
  }
}
void RpcPeer::Close() {
  ++transition_;
  closed_ = true;
  incoming_.clear();
  answered_.clear();
  answer_order_.clear();
  CancelOutgoing(487);
}
}  // namespace rtc_client
