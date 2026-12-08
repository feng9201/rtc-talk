// Copyright (c) 2026 rtc-rk-win contributors.
/**
 * @file message.cpp
 * @brief Bounded JSON envelope parsing, validation and serialization.
 */

#include "rtc_client/protocol/message.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace rtc_client::protocol {
namespace {
constexpr unsigned kMaxDepth = 32;

// Reject nesting before calling the recursive third-party parser. Escaped
// quotes and brackets inside strings do not contribute to the depth.
bool HasBoundedDepth(std::string_view text) {
  unsigned depth = 0;
  bool in_string = false;
  bool escaped = false;
  for (char character : text) {
    if (in_string) {
      if (escaped) {
        escaped = false;
      } else if (character == '\\') {
        escaped = true;
      } else if (character == '"') {
        in_string = false;
      }
    } else if (character == '"') {
      in_string = true;
    } else if (character == '{' || character == '[') {
      if (++depth > kMaxDepth + 1) {
        return false;
      }
    } else if (character == '}' || character == ']') {
      if (depth == 0) {
        return false;
      }
      --depth;
    }
  }
  return depth == 0 && !in_string;
}

bool CheckTree(const Json& value, unsigned depth = 0) {
  if (depth > kMaxDepth || (value.is_array() && value.size() > 1024) ||
      (value.is_object() && value.size() > 128) ||
      (value.is_string() &&
       value.get_ref<const std::string&>().size() > kMaxMessageBytes)) {
    return false;
  }
  if (value.is_structured()) {
    for (auto it = value.begin(); it != value.end(); ++it) {
      if ((value.is_object() && it.key().size() > 128) ||
          !CheckTree(it.value(), depth + 1)) {
        return false;
      }
    }
  }
  return true;
}

bool ValidId(const std::string& id) {
  if (id.empty() || id.size() > 128) {
    return false;
  }
  for (unsigned char character : id) {
    if (character < 0x21 || character > 0x7e) {
      return false;
    }
  }
  return true;
}

std::string Encode(Json object) {
  try {
    if (!CheckTree(object)) {
      return {};
    }
    std::string text = object.dump();
    return Decode(text) ? text : std::string{};
  } catch (const Json::exception&) {
    // A third-party serialization error (e.g. invalid UTF-8) is not a wire
    // value.
    return {};
  }
}

bool ReadIdentity(const Json& object, Message* message) {
  if (message->kind != Kind::kNotification) {
    const auto id = object.find("id");
    if (id == object.end() || !id->is_string() ||
        !ValidId(id->get_ref<const std::string&>())) {
      return false;
    }
    message->id = id->get<std::string>();
  }
  if (message->kind != Kind::kResponse) {
    const auto method = object.find("method");
    if (method == object.end() || !method->is_string() ||
        !ValidMethod(method->get_ref<const std::string&>())) {
      return false;
    }
    message->method = method->get<std::string>();
  }
  return true;
}

bool ReadResponse(const Json& object, Message* message) {
  if (message->kind != Kind::kResponse) {
    return true;
  }
  const auto ok = object.find("ok");
  if (ok == object.end() || !ok->is_boolean()) {
    return false;
  }
  message->ok = ok->get<bool>();
  if (!message->ok) {
    const auto error = object.find("error");
    if (error == object.end() || !error->is_object()) {
      return false;
    }
    const auto code = error->find("code");
    if (code == error->end() || !code->is_number_integer() || *code < 100 ||
        *code > 999) {
      return false;
    }
    message->error_code = code->get<int>();
  }
  return true;
}

std::optional<Message> DecodeEnvelope(Json object) {
  if (!object.is_object() || !CheckTree(object)) {
    return std::nullopt;
  }
  const auto version = object.find("v");
  const auto type = object.find("type");
  if (version == object.end() || !version->is_number_integer() ||
      *version != 1 || type == object.end() || !type->is_string()) {
    return std::nullopt;
  }
  Message message{};
  if (*type == "req") {
    message.kind = Kind::kRequest;
  } else if (*type == "res") {
    message.kind = Kind::kResponse;
  } else if (*type == "ntf") {
    message.kind = Kind::kNotification;
  } else {
    return std::nullopt;
  }
  if (!ReadIdentity(object, &message) || !ReadResponse(object, &message)) {
    return std::nullopt;
  }
  const auto data = object.find("data");
  if (data != object.end()) {
    if (!data->is_object()) {
      return std::nullopt;
    }
    message.data = std::move(*data);
  }
  return message;
}
}  // namespace

bool ValidMethod(std::string_view method) noexcept {
  if (method.empty() || method.size() > 128) {
    return false;
  }
  for (unsigned char character : method) {
    if (!((character >= 'a' && character <= 'z') ||
          (character >= 'A' && character <= 'Z') ||
          (character >= '0' && character <= '9') || character == '.' ||
          character == '_' || character == '-')) {
      return false;
    }
  }
  return true;
}

std::optional<Message> Decode(std::string_view text) {
  if (text.empty() || text.size() > kMaxMessageBytes ||
      !HasBoundedDepth(text)) {
    return std::nullopt;
  }
  try {
    Json object = Json::parse(text.begin(), text.end(), nullptr, false);
    return object.is_discarded() ? std::nullopt
                                 : DecodeEnvelope(std::move(object));
  } catch (const Json::exception&) {
    return std::nullopt;
  }
}

std::string Request(std::string id, std::string method, const Json& data) {
  return Encode({{"v", 1},
                 {"type", "req"},
                 {"id", std::move(id)},
                 {"method", std::move(method)},
                 {"data", data}});
}
std::string Success(std::string id, const Json& data) {
  return Encode({{"v", 1},
                 {"type", "res"},
                 {"id", std::move(id)},
                 {"ok", true},
                 {"data", data}});
}
std::string Failure(std::string id, int code) {
  return Encode({{"v", 1},
                 {"type", "res"},
                 {"id", std::move(id)},
                 {"ok", false},
                 {"error", {{"code", code}, {"msg", "request failed"}}}});
}
std::string Notification(std::string method, const Json& data) {
  return Encode({{"v", 1},
                 {"type", "ntf"},
                 {"method", std::move(method)},
                 {"data", data}});
}
}  // namespace rtc_client::protocol
