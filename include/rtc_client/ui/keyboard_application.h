// Copyright (c) 2026 rtc-rk-win contributors.
/** @file keyboard_application.h
 *  @brief Application-level touch keyboard routing, without session logic.
 */
#ifndef RTC_RK_CLIENT_UI_KEYBOARD_APPLICATION_H_
#define RTC_RK_CLIENT_UI_KEYBOARD_APPLICATION_H_
#include <QApplication>
#include <QEvent>
#include <QObject>
#include <QString>
#include <memory>
namespace rtc_client::ui {
class KeyboardApplication final : public QApplication {
 public:
  KeyboardApplication(int& argc, char** argv);
  ~KeyboardApplication() override;
  KeyboardApplication(const KeyboardApplication&) = delete;
  KeyboardApplication& operator=(const KeyboardApplication&) = delete;
  KeyboardApplication(KeyboardApplication&&) = delete;
  KeyboardApplication& operator=(KeyboardApplication&&) = delete;
  bool notify(QObject* object, QEvent* event) override;
  void SetKeyboardDictionary(QString filename);

 private:
  class Impl;
  std::unique_ptr<Impl> impl_;
};
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_KEYBOARD_APPLICATION_H_
