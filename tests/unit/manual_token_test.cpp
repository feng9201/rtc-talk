// Copyright (c) 2026 rtc-rk-win contributors.
/** @file manual_token_test.cpp
 *  @brief Bounded unverified JWT expiry projection; never an auth decision.
 */
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <chrono>
#include "token_input.h"
#include "test.h"
int main() {
  return TestMain([] {
    auto token = [](qint64 expiry) {
      const auto payload =
          QByteArray("{\"exp\":") + QByteArray::number(expiry) + '}';
      return QString::fromLatin1(
          "e30." +
          payload.toBase64(QByteArray::Base64UrlEncoding |
                           QByteArray::OmitTrailingEquals) +
          ".c2ln");
    };
    const auto now = QDateTime::currentSecsSinceEpoch();
    auto credential = rtc_client::ui::ReadManualToken(token(now + 60));
    CHECK(credential && credential->token == token(now + 60).toStdString());
    CHECK(credential->expires_at > std::chrono::steady_clock::now());
    CHECK(!rtc_client::ui::ReadManualToken(token(now - 1)));
    CHECK(!rtc_client::ui::ReadManualToken("not-a-jwt"));
    CHECK(!rtc_client::ui::ReadManualToken("e30.e30.c2ln"));
    CHECK(!rtc_client::ui::ReadManualToken(token(now + 60) + " "));
    CHECK(!rtc_client::ui::ReadManualToken(QString(8193, 'x')));
    credential = rtc_client::ui::ReadManualToken(token(now + 86400 * 3));
    CHECK(credential &&
          credential->expires_at - std::chrono::steady_clock::now() <=
              std::chrono::hours(24));
  });
}
