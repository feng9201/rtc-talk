// Copyright (c) 2026 rtc-rk-win contributors.
/** @file member_registry.cpp
 *  @brief Presence only; never projects role/media permissions into the UI.
 */
#include "member_registry.h"
#include <algorithm>
#include <cmath>
#include <set>
#include <string>
#include <utility>
#include <vector>
#include "rtc_client/application/members.h"
#include "rtc_client/protocol/message.h"
namespace rtc_client::engine {
namespace app = application;
namespace {
bool ReadText(const protocol::Json& data, const char* key, bool required,
              std::string* value) {
  const auto field = data.find(key);
  if (field == data.end()) {
    return !required;
  }
  if (!field->is_string()) {
    return false;
  }
  *value = field->get<std::string>();
  return (!required || !value->empty()) && value->size() <= 256 &&
         value->find('\0') == std::string::npos;
}
bool ReadBool(const protocol::Json& data, const char* key,
              std::optional<bool>* value) {
  const auto found = data.find(key);
  if (found == data.end())
    return true;
  if (!found->is_boolean())
    return false;
  *value = found->get<bool>();
  return true;
}
bool ReadPeer(const protocol::Json& data, app::RoomMember* member) {
  if (!data.is_object() || !ReadText(data, "uid", true, &member->uid) ||
      !ReadText(data, "display", false, &member->display) ||
      !ReadText(data, "role", false, &member->role) ||
      (!member->role.empty() && member->role != "host" &&
       member->role != "member"))
    return false;
  const auto audio = data.find("audio");
  if (audio != data.end() &&
      (!audio->is_object() || !ReadBool(*audio, "muted", &member->muted) ||
       !ReadBool(*audio, "speaking", &member->speaking)))
    return false;
  const auto video = data.find("video");
  return video == data.end() ||
         (video->is_object() && ReadBool(*video, "camera", &member->camera) &&
          ReadBool(*video, "screen", &member->screen));
}
}  // namespace
void MemberRegistry::Begin(std::string uid, std::string display) {
  Clear();
  ++state_.generation;
  self_ = {std::move(uid), std::move(display)};
  self_.muted = true;
  self_.camera = self_.screen = self_.speaking = false;
  joining_ = true;
}
void MemberRegistry::Clear() {
  if (joining_ || state_.ready || !state_.members.empty()) {
    ++state_.revision;
  }
  state_.ready = joining_ = false;
  state_.members.clear();
  pending_.clear();
  levels_deadline_.reset();
  self_ = {};
  state_.talk_mode.clear();
  state_.has_floor.reset();
  pending_floor_.reset();
}
bool MemberRegistry::Apply(const Event& event,
                           std::vector<app::RoomMember>* members) {
  const auto found = std::find_if(
      members->begin(), members->end(),
      [&](const auto& member) { return member.uid == event.member.uid; });
  if (event.update) {
    if (found == members->end())
      return true;
    const auto& patch = event.member;
    if (!patch.role.empty())
      found->role = patch.role;
    if (patch.muted)
      found->muted = patch.muted;
    if (patch.speaking)
      found->speaking = patch.speaking;
    if (patch.camera)
      found->camera = patch.camera;
    if (patch.screen)
      found->screen = patch.screen;
    if (patch.audio_level)
      found->audio_level = patch.audio_level;
    if (found->muted.value_or(false)) {
      found->audio_level.reset();
      found->speaking = false;
    }
    return true;
  }
  if (!event.joined) {
    if (found != members->end()) {
      members->erase(found);
    }
    return true;
  }
  if (found != members->end()) {
    *found = event.member;
    return true;
  }
  if (members->size() >= app::kMaxRoomMembers) {
    return false;
  }
  members->push_back(event.member);
  return true;
}
bool MemberRegistry::Complete(const protocol::Json& peers) {
  if (!joining_ || !peers.is_array() || peers.size() > app::kMaxRoomMembers) {
    return false;
  }
  std::vector<app::RoomMember> members{self_};
  std::set<std::string> identifiers;
  for (const auto& peer : peers) {
    app::RoomMember member;
    if (!ReadPeer(peer, &member) || !identifiers.insert(member.uid).second ||
        !Apply({true, member}, &members)) {
      return false;
    }
  }
  for (const auto& event : pending_) {
    if (!Apply(event, &members)) {
      return false;
    }
  }
  state_.members = std::move(members);
  if (pending_floor_)
    state_.has_floor = pending_floor_;
  pending_floor_.reset();
  state_.ready = true;
  joining_ = false;
  pending_.clear();
  ++state_.revision;
  return true;
}
bool MemberRegistry::Accept(Event event) {
  if (joining_) {
    if (pending_.size() >= app::kMaxRoomMembers) {
      return false;
    }
    pending_.push_back(std::move(event));
    return true;
  }
  if (state_.ready) {
    if (!Apply(event, &state_.members)) {
      return false;
    }
    ++state_.revision;
  }
  return true;
}
bool MemberRegistry::Joined(const protocol::Json& peer) {
  if (!joining_ && !state_.ready) {
    return true;
  }
  app::RoomMember member;
  return ReadPeer(peer, &member) && Accept({true, std::move(member)});
}
bool MemberRegistry::Left(const protocol::Json& data) {
  if (!joining_ && !state_.ready) {
    return true;
  }
  app::RoomMember member;
  return data.is_object() && ReadText(data, "uid", true, &member.uid) &&
         Accept({false, std::move(member)});
}
bool MemberRegistry::Context(const protocol::Json& room,
                             const protocol::Json& floor) {
  auto mode = state_.talk_mode;
  if (room.is_object() && room.contains("policy") &&
      room["policy"].contains("talk_mode")) {
    const auto& value = room["policy"]["talk_mode"];
    if (!value.is_string())
      return false;
    mode = value.get<std::string>();
    if (mode != "free" && mode != "ptt" && mode != "moderated")
      return false;
  }
  if (floor.is_object() && floor.contains("holder") && !Floor(floor))
    return false;
  if (mode != state_.talk_mode) {
    state_.talk_mode = std::move(mode);
    ++state_.revision;
  }
  return true;
}
bool MemberRegistry::Floor(const protocol::Json& data) {
  if (!joining_ && !state_.ready)
    return true;
  const auto holder = data.find("holder");
  if (!data.is_object() || holder == data.end() ||
      (!holder->is_null() && !holder->is_string()))
    return false;
  if (holder->is_string()) {
    const auto& uid = holder->get_ref<const std::string&>();
    if (uid.empty() || uid.size() > 256 || uid.find('\0') != std::string::npos)
      return false;
  }
  const bool owns =
      holder->is_string() && holder->get_ref<const std::string&>() == self_.uid;
  if (joining_)
    pending_floor_ = owns;
  else {
    state_.has_floor = owns;
    ++state_.revision;
  }
  return true;
}
bool MemberRegistry::Updated(const protocol::Json& data) {
  if (!joining_ && !state_.ready)
    return true;
  app::RoomMember member;
  return ReadPeer(data, &member) && Accept({true, std::move(member), true});
}
bool MemberRegistry::Levels(const protocol::Json& data) {
  if (!state_.ready)
    return true;
  const auto values = data.find("levels");
  if (!data.is_object() || values == data.end() || !values->is_array() ||
      values->size() > app::kMaxRoomMembers)
    return false;
  std::vector<app::RoomMember> patches;
  std::set<std::string> seen;
  for (const auto& value : *values) {
    app::RoomMember patch;
    const auto level = value.find("level");
    if (!value.is_object() || !ReadText(value, "uid", true, &patch.uid) ||
        !seen.insert(patch.uid).second || level == value.end() ||
        !level->is_number())
      return false;
    const double number = level->get<double>();
    if (!std::isfinite(number) || number < 0 || number > 1)
      return false;
    patch.audio_level = number;
    patch.speaking = number > 0.05;
    patches.push_back(std::move(patch));
  }
  for (auto& member : state_.members) {
    member.audio_level.reset();
    member.speaking = false;
  }
  for (const auto& patch : patches)
    Apply({true, patch, true}, &state_.members);
  levels_deadline_ = std::chrono::steady_clock::now() + std::chrono::seconds(2);
  ++state_.revision;
  return true;
}
void MemberRegistry::ExpireLevels(std::chrono::steady_clock::time_point now) {
  if (!levels_deadline_ || now < *levels_deadline_)
    return;
  levels_deadline_.reset();
  for (auto& member : state_.members) {
    member.audio_level.reset();
    member.speaking = false;
  }
  ++state_.revision;
}
}  // namespace rtc_client::engine
