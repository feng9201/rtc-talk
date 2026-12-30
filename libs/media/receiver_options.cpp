// Copyright (c) 2026 rtc-rk-win contributors.
/** @file receiver_options.cpp
 *  @brief Bound media configuration before any SDK or device side effects.
 */
#include "rtc_client/media/receiver.h"

#include <cmath>
#include <cstddef>
#include <string>

namespace rtc_client::media {
namespace {
bool Text(const std::string& text, std::size_t maximum, bool empty = false) {
  return (empty || !text.empty()) && text.size() <= maximum &&
         text.find('\0') == std::string::npos;
}
}  // namespace

bool ValidReceiverOptions(const ReceiverOptions& options) noexcept {
  if (!Text(options.output.identity, 256) ||
      options.output.identity == "default" || options.output.channels != 2 ||
      !std::isfinite(options.output.gain) || options.output.gain < 0 ||
      options.output.gain > 1 || options.ice_servers.size() > 16) {
    return false;
  }
  if (options.capture && (!Text(options.capture->identity, 256) ||
                          options.capture->identity == "default" ||
                          options.capture->channels != 1)) {
    return false;
  }
  if (options.video &&
      (options.generation == 0 || options.video->width <= 0 ||
       options.video->height <= 0 || options.video->width > 8192 ||
       options.video->height > 8192 || !Text(options.video->socket, 107) ||
       options.video->socket.front() != '/'))
    return false;
  for (const auto& server : options.ice_servers) {
    if (server.urls.empty() || server.urls.size() > 8 ||
        !Text(server.username, 512, true) ||
        !Text(server.credential, 1024, true)) {
      return false;
    }
    for (const auto& url : server.urls) {
      if (!Text(url, 2048) ||
          !(url.rfind("stun:", 0) == 0 || url.rfind("turn:", 0) == 0 ||
            url.rfind("turns:", 0) == 0)) {
        return false;
      }
      for (const unsigned char character : url) {
        if (character <= 0x20 || character >= 0x7f) {
          return false;
        }
      }
    }
  }
  return true;
}
}  // namespace rtc_client::media
