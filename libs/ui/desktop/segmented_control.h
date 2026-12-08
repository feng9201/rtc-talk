// Adapted from the user-owned Windows client UI; see
// docs/windows-ui-migration.md.
/** @file segmented_control.h
 *  @brief Portable Windows client visual component.
 */
#ifndef RTC_RK_CLIENT_UI_DESKTOP_SEGMENTED_CONTROL_H_
#define RTC_RK_CLIENT_UI_DESKTOP_SEGMENTED_CONTROL_H_

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QWidget>

namespace rtc_client::ui {

class SegmentedControl final : public QWidget {
  Q_OBJECT

 public:
  explicit SegmentedControl(bool compact = false, QWidget* parent = nullptr);

  void AddItem(const QString& id, const QString& text);
  void SetCurrentId(const QString& id);
  QString CurrentId() const;
  void SetEnabled(bool enabled);

 signals:
  void CurrentIdChanged(const QString& id);

 private:
  QButtonGroup* group_;
  QHBoxLayout* layout_;
  bool compact_;
};

}  // namespace rtc_client::ui

#endif  // RTC_RK_CLIENT_UI_DESKTOP_SEGMENTED_CONTROL_H_
