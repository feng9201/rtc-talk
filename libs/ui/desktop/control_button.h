// Adapted from the user-owned Windows client UI; see
// docs/windows-ui-migration.md.
/** @file control_button.h
 *  @brief Portable Windows client visual component.
 */
#ifndef RTC_RK_CLIENT_UI_DESKTOP_CONTROL_BUTTON_H_
#define RTC_RK_CLIENT_UI_DESKTOP_CONTROL_BUTTON_H_

#include "theme.h"

#include <QWidget>

class QLabel;

namespace rtc_client::ui {

class IconButton;

class ControlButton final : public QWidget {
  Q_OBJECT

 public:
  explicit ControlButton(theme::Icon icon, const QString& text,
                         QWidget* parent = nullptr);

  void SetIcon(theme::Icon icon);
  void SetText(const QString& text);
  void SetTone(const QString& tone);
  void setEnabledState(bool enabled);
  IconButton* button() const { return button_; }

 signals:
  void clicked();
  void pressed();
  void released();

 private:
  IconButton* button_ = nullptr;
  QLabel* label_ = nullptr;
};

}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_DESKTOP_CONTROL_BUTTON_H_
