// Copyright (c) 2026 rtc-rk-win contributors.
/** @file token_input.cpp
 *  @brief Windows JWT expiry projection adapted without credential persistence.
 */
#include "token_input.h"
#include <QByteArray>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <algorithm>
#include <chrono>
#include <cmath>
namespace rtc_client::ui {
std::optional<identity::Credential> ReadManualToken(const QString& text) {
  const auto bytes = text.toUtf8();
  if (bytes.isEmpty() || bytes.size() > 8192) {
    return std::nullopt;
  }
  const auto parts = bytes.split('.');
  if (parts.size() != 3) {
    return std::nullopt;
  }
  const QRegularExpression alphabet("^[A-Za-z0-9_-]+$");
  for (const auto& part : parts) {
    if (!alphabet.match(QString::fromLatin1(part)).hasMatch()) {
      return std::nullopt;
    }
  }
  const auto payload =
      QByteArray::fromBase64(parts[1], QByteArray::Base64UrlEncoding);
  if (payload.toBase64(QByteArray::Base64UrlEncoding |
                       QByteArray::OmitTrailingEquals) != parts[1]) {
    return std::nullopt;
  }
  const auto document = QJsonDocument::fromJson(payload);
  if (!document.isObject()) {
    return std::nullopt;
  }
  const auto exp = document.object().value("exp");
  const double seconds = exp.toDouble(-1);
  if (!exp.isDouble() || !std::isfinite(seconds) ||
      seconds != std::floor(seconds) || seconds <= 0 ||
      seconds > 100000000000.0) {
    return std::nullopt;
  }
  const auto remaining = static_cast<qint64>(seconds * 1000) -
                         QDateTime::currentMSecsSinceEpoch() - 5000;
  if (remaining <= 0) {
    return std::nullopt;
  }
  // Unverified claims grant no permissions. Bound lifetime; authentication is
  // remote.
  const auto lifetime = std::min<qint64>(remaining, 86400000);
  return identity::Credential{
      bytes.toStdString(),
      std::chrono::steady_clock::now() + std::chrono::milliseconds(lifetime)};
}
}  // namespace rtc_client::ui
