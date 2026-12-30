// Copyright (c) 2026 rtc-rk-win contributors.
/** @file settings.cpp
 *  @brief Strict JSON settings and atomic POSIX persistence for RK/Linux.
 */
#include "rtc_client/engine/settings.h"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "rtc_client/media/receiver.h"
#include "rtc_client/signaling/transport.h"

namespace rtc_client::engine {
namespace {
using Json = nlohmann::json;
constexpr std::size_t kMaxSettingsBytes = 16384;

class File final {
 public:
  explicit File(int descriptor) : descriptor_(descriptor) {}
  ~File() {
    if (descriptor_ >= 0) {
      close(descriptor_);
    }
  }
  File(const File&) = delete;
  File& operator=(const File&) = delete;
  int get() const { return descriptor_; }

 private:
  const int descriptor_;
};

bool BoundedInteger(const Json& object, const char* key, std::uint64_t minimum,
                    std::uint64_t maximum) {
  const auto found = object.find(key);
  if (found == object.end()) {
    return true;
  }
  if (!found->is_number_integer() ||
      (found->is_number_unsigned() ? false : found->get<std::int64_t>() < 0)) {
    return false;
  }
  const auto value = found->get<std::uint64_t>();
  return value >= minimum && value <= maximum;
}

bool Valid(const SessionEngineOptions& options, bool development = false) {
  TransportOptions transport;
  transport.url = options.endpoint;
  transport.ca_file = options.ca_file;
  transport.development_allow_ws = development;
  transport.connect_timeout = options.control.action_timeout;
  return application::SupportedMediaPreference(options.media_preference) &&
         (development || !options.development_allow_ws) &&
         (!options.audio_receive ||
          media::ValidReceiverOptions({*options.audio_receive,
                                       {},
                                       options.video_receive,
                                       1,
                                       options.audio_capture})) &&
         (!options.video_receive || options.audio_receive.has_value()) &&
         (!options.audio_capture || options.audio_receive.has_value()) &&
         options.endpoint.size() <= 2048 && options.ca_file.size() <= 4096 &&
         options.ca_file.find('\0') == std::string::npos &&
         WsTransport::ValidOptions(transport) &&
         options.command_capacity >= 1 && options.command_capacity <= 4096 &&
         options.control.result_capacity >= 1 &&
         options.control.result_capacity <= 4096 &&
         options.tick_interval.count() >= 1 &&
         options.tick_interval.count() <= 100 &&
         options.control.action_timeout.count() >= 100 &&
         options.control.action_timeout.count() <= 30000 &&
         options.control.shutdown_timeout.count() >= 100 &&
         options.control.shutdown_timeout.count() <= 120000;
}
}  // namespace

SettingsResult DecodeSettings(std::string_view text, SettingsPolicy policy) {
  if (text.size() > kMaxSettingsBytes) {
    return {{}, SettingsError::kTooLarge};
  }
  bool duplicate = false;
  std::map<int, std::set<std::string>> keys;
  const auto object = Json::parse(
      text.begin(), text.end(),
      [&duplicate, &keys](int depth, Json::parse_event_t event, Json& value) {
        if (event == Json::parse_event_t::object_start) {
          keys[depth + 1].clear();
        }
        if (event == Json::parse_event_t::key &&
            !keys[depth].insert(value.get<std::string>()).second) {
          duplicate = true;
        }
        return true;
      },
      false);
  if (object.is_discarded() || !object.is_object() || duplicate) {
    return {{}, SettingsError::kSyntax};
  }
  if (!object.contains("schema_version") ||
      !BoundedInteger(object, "schema_version", 1, 1)) {
    return {{}, SettingsError::kVersion};
  }
  const std::set<std::string> allowed{
      "schema_version",    "endpoint",
      "ca_file",           "command_capacity",
      "result_capacity",   "tick_ms",
      "action_timeout_ms", "shutdown_timeout_ms",
      "audio_receive",     "video_receive",
      "audio_capture",     "media_mode"};
  for (const auto& item : object.items()) {
    if (allowed.count(item.key()) == 0) {
      return {{}, SettingsError::kUnknownField};
    }
  }
  if (!object.contains("endpoint") || !object["endpoint"].is_string() ||
      (object.contains("ca_file") && !object["ca_file"].is_string()) ||
      !BoundedInteger(object, "command_capacity", 1, 4096) ||
      !BoundedInteger(object, "result_capacity", 1, 4096) ||
      !BoundedInteger(object, "tick_ms", 1, 100) ||
      !BoundedInteger(object, "action_timeout_ms", 100, 30000) ||
      !BoundedInteger(object, "shutdown_timeout_ms", 100, 120000)) {
    return {{}, SettingsError::kInvalidValue};
  }
  SessionEngineOptions options;
  if (object.contains("media_mode")) {
    if (!object["media_mode"].is_string()) {
      return {{}, SettingsError::kInvalidValue};
    }
    const auto preference = application::ParseMediaPreference(
        object["media_mode"].get<std::string>());
    if (!preference) {
      return {{}, SettingsError::kInvalidValue};
    }
    // Legacy standalone P2P settings migrate to the supported automatic mode.
    options.media_preference = *preference == application::MediaPreference::kP2p
                                   ? application::MediaPreference::kAuto
                                   : *preference;
  }
  if (object.contains("audio_receive")) {
    const auto& audio = object["audio_receive"];
    if (!audio.is_object()) {
      return {{}, SettingsError::kInvalidValue};
    }
    for (const auto& item : audio.items()) {
      if (item.key() != "device_identity" && item.key() != "channels" &&
          item.key() != "gain") {
        return {{}, SettingsError::kUnknownField};
      }
    }
    if (!audio.contains("device_identity") ||
        !audio["device_identity"].is_string() ||
        !BoundedInteger(audio, "channels", 2, 2) ||
        (audio.contains("gain") && !audio["gain"].is_number())) {
      return {{}, SettingsError::kInvalidValue};
    }
    options.audio_receive = media::OutputProfile{
        audio["device_identity"].get<std::string>(),
        audio.value("channels", 2u), audio.value("gain", 0.25)};
  }
  if (object.contains("audio_capture")) {
    const auto& capture = object["audio_capture"];
    if (!capture.is_object() || capture.size() != 1 ||
        !capture.contains("device_identity") ||
        !capture["device_identity"].is_string())
      return {{}, SettingsError::kInvalidValue};
    options.audio_capture =
        media::CaptureProfile{capture["device_identity"].get<std::string>(), 1};
    if (options.audio_capture->identity.rfind("hw:CARD=", 0) != 0)
      return {{}, SettingsError::kInvalidValue};
  }
  if (object.contains("video_receive")) {
    const auto& video = object["video_receive"];
    if (!video.is_object() || !video.contains("socket") ||
        !video["socket"].is_string() || !video.contains("width") ||
        !video.contains("height") || !BoundedInteger(video, "width", 1, 8192) ||
        !BoundedInteger(video, "height", 1, 8192))
      return {{}, SettingsError::kInvalidValue};
    for (const auto& entry : video.items())
      if (entry.key() != "socket" && entry.key() != "width" &&
          entry.key() != "height")
        return {{}, SettingsError::kUnknownField};
    options.video_receive =
        WaylandCanvas{video["width"].get<int>(), video["height"].get<int>(),
                      video["socket"].get<std::string>()};
  }
  options.development_allow_ws =
      policy == SettingsPolicy::kDevelopmentPlaintext;
  options.endpoint = object["endpoint"].get<std::string>();
  options.ca_file = object.value("ca_file", std::string{});
  options.command_capacity = object.value("command_capacity", std::size_t{64});
  options.control.result_capacity =
      object.value("result_capacity", std::size_t{64});
  options.tick_interval =
      std::chrono::milliseconds(object.value("tick_ms", 10));
  options.control.action_timeout =
      std::chrono::milliseconds(object.value("action_timeout_ms", 8000));
  options.control.shutdown_timeout =
      std::chrono::milliseconds(object.value("shutdown_timeout_ms", 12000));
  if (!Valid(options, options.development_allow_ws)) {
    return {{}, SettingsError::kInvalidValue};
  }
  return {options, SettingsError::kNone};
}

SettingsResult LoadSettings(const std::string& filename,
                            SettingsPolicy policy) {
  if (filename.empty() || filename.find('\0') != std::string::npos) {
    return {{}, SettingsError::kInvalidValue};
  }
  File file(
      open(filename.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK));
  struct stat info {};
  if (file.get() < 0 || fstat(file.get(), &info) != 0 ||
      !S_ISREG(info.st_mode)) {
    return {{}, SettingsError::kIo};
  }
  if (info.st_size > static_cast<off_t>(kMaxSettingsBytes)) {
    return {{}, SettingsError::kTooLarge};
  }
  std::string text;
  char buffer[1024];
  for (;;) {
    const auto count = read(file.get(), buffer, sizeof(buffer));
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count < 0) {
      return {{}, SettingsError::kIo};
    }
    if (count == 0) {
      break;
    }
    text.append(buffer, static_cast<std::size_t>(count));
    if (text.size() > kMaxSettingsBytes) {
      return {{}, SettingsError::kTooLarge};
    }
  }
  return DecodeSettings(text, policy);
}

std::optional<std::string> EncodeSettings(const SessionEngineOptions& options,
                                          SettingsPolicy policy) {
  if (!Valid(options, policy == SettingsPolicy::kDevelopmentPlaintext)) {
    return std::nullopt;
  }
  Json object{
      {"schema_version", 1},
      {"endpoint", options.endpoint},
      {"media_mode",
       std::string(application::MediaPreferenceName(options.media_preference))},
      {"ca_file", options.ca_file},
      {"command_capacity", options.command_capacity},
      {"result_capacity", options.control.result_capacity},
      {"tick_ms", options.tick_interval.count()},
      {"action_timeout_ms", options.control.action_timeout.count()},
      {"shutdown_timeout_ms", options.control.shutdown_timeout.count()}};
  if (options.video_receive) {
    object["video_receive"] = {{"width", options.video_receive->width},
                               {"height", options.video_receive->height},
                               {"socket", options.video_receive->socket}};
  }
  if (options.audio_capture)
    object["audio_capture"] = {
        {"device_identity", options.audio_capture->identity}};
  if (options.audio_receive) {
    object["audio_receive"] = {
        {"device_identity", options.audio_receive->identity},
        {"channels", options.audio_receive->channels},
        {"gain", options.audio_receive->gain}};
  }
  try {
    auto text = object.dump(2) + '\n';
    if (text.size() > kMaxSettingsBytes) {
      return std::nullopt;
    }
    return text;
  } catch (const Json::type_error&) {
    return std::nullopt;
  }
}

namespace {
SettingsError PersistSettings(const std::string& filename,
                              const SessionEngineOptions& options,
                              SettingsPolicy policy, bool create) {
  if (!Valid(options, policy == SettingsPolicy::kDevelopmentPlaintext) ||
      filename.empty() || filename.find('\0') != std::string::npos) {
    return SettingsError::kInvalidValue;
  }
  const auto separator = filename.find_last_of('/');
  const std::string directory =
      separator == std::string::npos ? "." : filename.substr(0, separator + 1);
  const std::string name =
      filename.substr(separator == std::string::npos ? 0 : separator + 1);
  if (name.empty() || name == "." || name == "..") {
    return SettingsError::kInvalidValue;
  }
  File parent(open(directory.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC));
  struct stat info {};
  if (create && parent.get() >= 0 &&
      fstatat(parent.get(), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0) {
    return SettingsError::kAlreadyExists;
  }
  if (parent.get() < 0 ||
      (fstatat(parent.get(), name.c_str(), &info, AT_SYMLINK_NOFOLLOW) == 0
           ? !S_ISREG(info.st_mode)
           : errno != ENOENT)) {
    return SettingsError::kIo;
  }
  Json object{
      {"schema_version", 1},
      {"endpoint", options.endpoint},
      {"media_mode",
       std::string(application::MediaPreferenceName(options.media_preference))},
      {"ca_file", options.ca_file},
      {"command_capacity", options.command_capacity},
      {"result_capacity", options.control.result_capacity},
      {"tick_ms", options.tick_interval.count()},
      {"action_timeout_ms", options.control.action_timeout.count()},
      {"shutdown_timeout_ms", options.control.shutdown_timeout.count()}};
  if (options.video_receive) {
    object["video_receive"] = {{"width", options.video_receive->width},
                               {"height", options.video_receive->height},
                               {"socket", options.video_receive->socket}};
  }
  if (options.audio_capture)
    object["audio_capture"] = {
        {"device_identity", options.audio_capture->identity}};
  if (options.audio_receive) {
    object["audio_receive"] = {
        {"device_identity", options.audio_receive->identity},
        {"channels", options.audio_receive->channels},
        {"gain", options.audio_receive->gain}};
  }
  std::string text;
  try {
    text = object.dump(2) + '\n';
  } catch (const Json::type_error&) {
    // Invalid UTF-8 in a programmatically supplied path, not a file error.
    return SettingsError::kInvalidValue;
  }
  if (text.size() > kMaxSettingsBytes) {
    return SettingsError::kTooLarge;
  }
  static std::atomic<std::uint64_t> sequence{0};
  const auto temporary = ".rtc-settings-" + std::to_string(getpid()) + "-" +
                         std::to_string(sequence.fetch_add(1));
  File file(openat(parent.get(), temporary.c_str(),
                   O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600));
  if (file.get() < 0) {
    return SettingsError::kIo;
  }
  bool success = true;
  std::size_t written = 0;
  while (written < text.size()) {
    const auto count =
        write(file.get(), text.data() + written, text.size() - written);
    if (count < 0 && errno == EINTR) {
      continue;
    }
    if (count <= 0) {
      success = false;
      break;
    }
    written += static_cast<std::size_t>(count);
  }
  success = success && fsync(file.get()) == 0;
  if (success && create) {
    // linkat publishes the fsynced inode without replacing a racing creator.
    if (linkat(parent.get(), temporary.c_str(), parent.get(), name.c_str(),
               0) != 0) {
      const auto error =
          errno == EEXIST ? SettingsError::kAlreadyExists : SettingsError::kIo;
      unlinkat(parent.get(), temporary.c_str(), 0);
      return error;
    }
    success = unlinkat(parent.get(), temporary.c_str(), 0) == 0;
  } else if (success) {
    success = renameat(parent.get(), temporary.c_str(), parent.get(),
                       name.c_str()) == 0;
  }
  if (!success) {
    unlinkat(parent.get(), temporary.c_str(), 0);
    return SettingsError::kIo;
  }
  return fsync(parent.get()) == 0 ? SettingsError::kNone : SettingsError::kIo;
}

}  // namespace
SettingsError SaveSettings(const std::string& filename,
                           const SessionEngineOptions& options,
                           SettingsPolicy policy) {
  return PersistSettings(filename, options, policy, false);
}
SettingsError CreateSettings(const std::string& filename,
                             const SessionEngineOptions& options,
                             SettingsPolicy policy) {
  return PersistSettings(filename, options, policy, true);
}
}  // namespace rtc_client::engine
