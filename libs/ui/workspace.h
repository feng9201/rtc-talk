// Copyright (c) 2026 rtc-rk-win contributors.
/** @file workspace.h
 *  @brief Product page widgets; session orchestration belongs to the host.
 */
#ifndef RTC_RK_CLIENT_UI_WORKSPACE_H_
#define RTC_RK_CLIENT_UI_WORKSPACE_H_
class QCheckBox;
class QAbstractButton;
class QComboBox;
class QStackedWidget;
class QGridLayout;
class QFrame;
class QLabel;
class QCommandLineParser;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;
class QSpinBox;
class QSlider;
class QWidget;
namespace rtc_client::ui {
class SegmentedControl;
struct Workspace final {
  QLineEdit *config, *uid, *room, *display, *endpoint, *ca_file,
      *output_identity, *manual_token;
  QCheckBox *override_gain, *development_auth, *receive_audio;
  QSlider* gain;
  QAbstractButton* mute;
  QLabel *gain_value, *gain_state;
  QSlider* saved_gain;
  QLineEdit* capture_identity = nullptr;
  QComboBox* capture_device = nullptr;
  QComboBox* room_capture_device = nullptr;
  QLabel* capture_hint = nullptr;
  QLabel* room_capture_hint = nullptr;
  QAbstractButton* microphone = nullptr;
  QComboBox* authentication;
  QComboBox* media_preference;
  QLabel* media_mode;
  QPushButton* show_token;
  QPushButton* save_preferences;
  QListWidget* members;
  QStackedWidget* pages;
  QGridLayout* stage;
  QLabel* stage_hint;
  QWidget* diagnostics = nullptr;
  SegmentedControl *stage_filter = nullptr, *stage_layout = nullptr;
  QLabel* member_policy = nullptr;
  QComboBox* playback_devices;
  QAbstractButton* stop;
  QAbstractButton* device_settings = nullptr;
  QPushButton* prejoin_device_settings = nullptr;
  QPushButton* sidebar_device_settings = nullptr;
  QPushButton* retry = nullptr;
  QPushButton *start, *apply_gain, *quit, *load_config, *save_config,
      *new_config, *browse_config, *refresh_devices;
  QLabel *status, *audio, *statistics, *output, *summary, *room_title,
      *config_message, *devices_message, *members_summary;
};
Workspace CreateWorkspace(QWidget* owner, const QCommandLineParser& arguments);
}  // namespace rtc_client::ui
#endif  // RTC_RK_CLIENT_UI_WORKSPACE_H_
