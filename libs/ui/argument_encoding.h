// Copyright (c) 2026 rtc-rk-win contributors.
/** @file argument_encoding.h
 *  @brief UTF-8 process arguments on minimal RK systems without a UTF-8 locale.
 */
#ifndef RTC_RK_CLIENT_UI_ARGUMENT_ENCODING_H_
#define RTC_RK_CLIENT_UI_ARGUMENT_ENCODING_H_
#include <QTextCodec>
namespace rtc_client::ui {
/** Must run before QApplication decodes argv through fromLocal8Bit. */
inline void ConfigureUtf8Arguments() {
  QTextCodec::setCodecForLocale(QTextCodec::codecForName("UTF-8"));
}
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_ARGUMENT_ENCODING_H_
