// Adapted from the user-owned Windows client UI; see
// docs/windows-ui-migration.md.
/** @file icon_button.h
 *  @brief Portable Windows client visual component.
 */
#ifndef RTC_RK_CLIENT_UI_DESKTOP_ICON_BUTTON_H_
#define RTC_RK_CLIENT_UI_DESKTOP_ICON_BUTTON_H_

#include "theme.h"

#include <QAbstractButton>

namespace rtc_client::ui {

class IconButton final : public QAbstractButton {
  Q_OBJECT

 public:
  explicit IconButton(theme::Icon icon, QWidget* parent = nullptr);

  void SetIcon(theme::Icon icon);
  void SetTone(const QString& tone);
  void SetDiameter(int diameter);
  QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void enterEvent(QEvent* event) override;
  void leaveEvent(QEvent* event) override;

 private:
  theme::Icon icon_;
  QString tone_ = QStringLiteral("default");
  int diameter_ = 42;
  bool hovered_ = false;
};

}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_DESKTOP_ICON_BUTTON_H_
