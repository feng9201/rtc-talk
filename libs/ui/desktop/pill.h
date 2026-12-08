// Adapted from the user-owned Windows client UI; see
// docs/windows-ui-migration.md.
/** @file pill.h
 *  @brief Portable Windows client visual component.
 */
#ifndef RTC_RK_CLIENT_UI_DESKTOP_PILL_H_
#define RTC_RK_CLIENT_UI_DESKTOP_PILL_H_

#include <QWidget>

namespace rtc_client::ui {

class Pill final : public QWidget {
  Q_OBJECT

 public:
  explicit Pill(const QString& text = {},
                const QString& tone = QStringLiteral("default"),
                QWidget* parent = nullptr);

  void setText(const QString& text);
  void SetTone(const QString& tone);
  QSize sizeHint() const override;

 protected:
  void paintEvent(QPaintEvent* event) override;

 private:
  QString text_;
  QString tone_;
};

}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_DESKTOP_PILL_H_
