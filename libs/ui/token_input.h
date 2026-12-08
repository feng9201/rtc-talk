// Copyright (c) 2026 rtc-rk-win contributors.
/** @file token_input.h
 *  @brief JWT expiry only bounds local lifetime; server authenticates the
 * token.
 */
#ifndef RTC_RK_CLIENT_UI_TOKEN_INPUT_H_
#define RTC_RK_CLIENT_UI_TOKEN_INPUT_H_
#include <QString>
#include <optional>
#include "rtc_client/identity/credential.h"
namespace rtc_client::ui {
std::optional<identity::Credential> ReadManualToken(const QString& text);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_TOKEN_INPUT_H_
