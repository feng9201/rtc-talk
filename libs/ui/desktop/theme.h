// Adapted from the user-owned Windows client UI; see
// docs/windows-ui-migration.md.
/** @file theme.h
 *  @brief Portable Windows client visual component.
 */
#ifndef RTC_RK_CLIENT_UI_DESKTOP_THEME_H_
#define RTC_RK_CLIENT_UI_DESKTOP_THEME_H_

#include <QColor>
#include <QPixmap>
#include <QString>

class QApplication;
class QFrame;
class QLabel;
class QPushButton;
class QWidget;

namespace rtc_client::ui::theme {

enum class Icon {
  Mic,
  MicOff,
  Camera,
  CameraOff,
  Screen,
  Settings,
  Leave,
  Users,
  Headphones,
  HeadphonesOff,
  Grid,
  Focus,
  Close,
  Maximize,
  Minimize,
  Crown,
  Clock,
  Refresh,
  More,
};

void Apply(QApplication& app);
QPixmap Pixmap(Icon icon, int size,
               const QColor& color = QColor(QStringLiteral("#e7eef4")));

QFrame* Card(QWidget* parent,
             const QString& object_name = QStringLiteral("Card"));
QLabel* Label(const QString& text, const QString& object_name,
              QWidget* parent = nullptr);
QPushButton* Button(const QString& text, const QString& kind,
                    QWidget* parent = nullptr);
QString AvatarText(const QString& name);
QString FormatDuration(qint64 seconds);

}  // namespace rtc_client::ui::theme

#endif  // RTC_RK_CLIENT_UI_DESKTOP_THEME_H_
