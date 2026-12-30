// Copyright (c) 2026 rtc-rk-win contributors.
/** @file development_identity.cpp
 *  @brief Bounded HTTP(S) development credential retrieval via platform curl.
 */
#include "rtc_client/identity/development_identity.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

#include <curl/curl.h>
#include <nlohmann/json.hpp>

#include "rtc_client/signaling/transport.h"

namespace rtc_client::identity {
namespace {
std::atomic<bool> curl_claimed{false};
constexpr std::size_t kMaxResponse = 16384;

bool Identifier(const std::string& value, bool allow_at = false) {
  return !value.empty() && value.size() <= 64 &&
         std::all_of(
             value.begin(), value.end(), [allow_at](unsigned char character) {
               return (character >= 'a' && character <= 'z') ||
                      (character >= 'A' && character <= 'Z') ||
                      (character >= '0' && character <= '9') ||
                      character == '_' || character == '-' ||
                      character == '.' || (allow_at && character == '@');
             });
}

struct Transfer {
  std::string body;
  const std::function<bool()>* cancelled;
  bool aborted = false;
};

std::size_t Receive(char* data, std::size_t size, std::size_t count,
                    void* context) noexcept {
  auto& transfer = *static_cast<Transfer*>(context);
  if (size == 0 || count > kMaxResponse / size ||
      transfer.body.size() > kMaxResponse - size * count) {
    return 0;
  }
  try {
    transfer.body.append(data, size * count);
    return size * count;
  } catch (...) {
    return 0;
  }
}

int Progress(void* context, curl_off_t, curl_off_t, curl_off_t,
             curl_off_t) noexcept {
  auto& transfer = *static_cast<Transfer*>(context);
  try {
    transfer.aborted = (*transfer.cancelled)();
  } catch (...) {
    transfer.aborted = true;
  }
  return transfer.aborted ? 1 : 0;
}

IdentityResult Decode(const std::string& body, const std::string& uid) {
  bool duplicate = false;
  std::set<std::string> keys;
  const auto data = nlohmann::json::parse(
      body,
      [&duplicate, &keys](int depth, nlohmann::json::parse_event_t event,
                          nlohmann::json& value) {
        if (event == nlohmann::json::parse_event_t::key && depth == 1 &&
            !keys.insert(value.get<std::string>()).second) {
          duplicate = true;
        }
        return true;
      },
      false);
  if (duplicate || !data.is_object() || !data.contains("token") ||
      !data["token"].is_string() || !data.contains("uid") ||
      !data["uid"].is_string() || data["uid"] != uid || !data.contains("exp") ||
      !data["exp"].is_number_unsigned()) {
    return {{}, IdentityError::kResponse};
  }
  const auto now = std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
  const auto expiry = data["exp"].get<std::uint64_t>();
  auto token = data["token"].get<std::string>();
  if (now < 0 || expiry <= static_cast<std::uint64_t>(now) + 5 ||
      expiry > static_cast<std::uint64_t>(now) + 86400 || token.empty() ||
      token.size() > 8192 ||
      !std::all_of(token.begin(), token.end(), [](unsigned char character) {
        return character >= 0x21 && character <= 0x7e;
      })) {
    return {{}, IdentityError::kResponse};
  }
  const auto remaining = std::chrono::seconds(expiry - now - 5);
  return {Credential{std::move(token),
                     std::chrono::steady_clock::now() + remaining},
          IdentityError::kNone};
}
}  // namespace

std::unique_ptr<DevelopmentIdentity> DevelopmentIdentity::Create() {
  if (curl_claimed.exchange(true)) {
    return nullptr;
  }
  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
    curl_claimed.store(false);
    return nullptr;
  }
  const auto* version = curl_version_info(CURLVERSION_NOW);
  if (!version || !(version->features & CURL_VERSION_ASYNCHDNS)) {
    // NOSIGNAL plus a synchronous resolver cannot enforce a DNS deadline.
    curl_global_cleanup();
    curl_claimed.store(false);
    return nullptr;
  }
  try {
    return std::unique_ptr<DevelopmentIdentity>(new DevelopmentIdentity);
  } catch (...) {
    curl_global_cleanup();
    curl_claimed.store(false);
    return nullptr;
  }
}

DevelopmentIdentity::~DevelopmentIdentity() {
  curl_global_cleanup();
  curl_claimed.store(false);
}

IdentityResult DevelopmentIdentity::Fetch(
    const std::string& endpoint, const std::string& ca_file,
    const std::string& uid, const std::string& room, bool allow_plaintext,
    const std::function<bool()>& cancelled, std::chrono::milliseconds budget) {
  if (budget.count() <= 0)
    return {{}, IdentityError::kCancelled};
  const long timeout =
      static_cast<long>(std::min<std::int64_t>(5000, budget.count()));
  TransportOptions transport;
  transport.url = endpoint;
  transport.development_allow_ws = allow_plaintext;
  if (!WsTransport::ValidOptions(transport) || !Identifier(uid, true) ||
      !Identifier(room) || !cancelled ||
      ca_file.find('\0') != std::string::npos) {
    return {{}, IdentityError::kResponse};
  }
  const bool secure = endpoint.rfind("wss://", 0) == 0;
  const std::size_t prefix = secure ? 6 : 5;
  constexpr std::string_view kPath = "/talk/v1/ws";
  const auto url =
      std::string(secure ? "https://" : "http://") +
      endpoint.substr(prefix, endpoint.size() - prefix - kPath.size()) +
      "/dev/token?uid=" + uid + "&rooms=" + room + "&ttl=3600";
  auto handle = std::unique_ptr<CURL, decltype(&curl_easy_cleanup)>(
      curl_easy_init(), curl_easy_cleanup);
  if (!handle) {
    return {{}, IdentityError::kNetwork};
  }
  Transfer transfer{{}, &cancelled};
  if (Progress(&transfer, 0, 0, 0, 0) != 0) {
    return {{}, IdentityError::kCancelled};
  }
  CURL* curl = handle.get();
  if (curl_easy_setopt(curl, CURLOPT_URL, url.c_str()) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_NOPROXY, "*") != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_PROXY, "") != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS,
                       std::min(2000L, timeout)) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, timeout) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, Receive) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_WRITEDATA, &transfer) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, Progress) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &transfer) != CURLE_OK ||
      curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L) != CURLE_OK ||
      (!ca_file.empty() &&
       curl_easy_setopt(curl, CURLOPT_CAINFO, ca_file.c_str()) != CURLE_OK)) {
    return {{}, IdentityError::kNetwork};
  }
  const auto result = curl_easy_perform(curl);
  if (transfer.aborted) {
    return {{}, IdentityError::kCancelled};
  }
  if (result != CURLE_OK) {
    const bool tls = result == CURLE_PEER_FAILED_VERIFICATION ||
                     result == CURLE_SSL_CONNECT_ERROR ||
                     result == CURLE_SSL_CACERT_BADFILE;
    return {{}, tls ? IdentityError::kTls : IdentityError::kNetwork};
  }
  long status = 0;
  if (curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status) != CURLE_OK ||
      status != 200) {
    return {{}, IdentityError::kHttp};
  }
  return Decode(transfer.body, uid);
}

}  // namespace rtc_client::identity
