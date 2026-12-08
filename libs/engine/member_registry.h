// Copyright (c) 2026 rtc-rk-win contributors.
/** @file member_registry.h
 *  @brief Private presence adapter; handles notifications before join response.
 */
#ifndef RTC_RK_CLIENT_ENGINE_MEMBER_REGISTRY_H_
#define RTC_RK_CLIENT_ENGINE_MEMBER_REGISTRY_H_
#include <chrono>
#include <optional>
#include <string>
#include <vector>
#include "rtc_client/application/members.h"
#include "rtc_client/protocol/message.h"
namespace rtc_client::engine {
class MemberRegistry final {
 public:
  void Begin(std::string uid, std::string display);
  bool Complete(const protocol::Json& peers);
  bool Joined(const protocol::Json& peer);
  bool Left(const protocol::Json& data);
  bool Updated(const protocol::Json& data);
  bool Context(const protocol::Json& room, const protocol::Json& floor);
  bool Floor(const protocol::Json& data);
  bool Levels(const protocol::Json& data);
  void ExpireLevels(std::chrono::steady_clock::time_point now =
                        std::chrono::steady_clock::now());
  void Clear();
  bool ready() const { return state_.ready; }
  application::MembersSnapshot snapshot() const { return state_; }

 private:
  struct Event {
    bool joined;
    application::RoomMember member;
    bool update = false;
  };
  bool Apply(const Event& event, std::vector<application::RoomMember>* members);
  bool Accept(Event event);
  application::MembersSnapshot state_;
  application::RoomMember self_;
  std::vector<Event> pending_;
  bool joining_ = false;
  std::optional<bool> pending_floor_;
  std::optional<std::chrono::steady_clock::time_point> levels_deadline_;
};
}  // namespace rtc_client::engine
#endif  // RTC_RK_CLIENT_ENGINE_MEMBER_REGISTRY_H_
