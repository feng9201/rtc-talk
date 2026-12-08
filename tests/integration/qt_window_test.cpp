// Copyright (c) 2026 rtc-rk-win contributors.
/** @file qt_window_test.cpp
 *  @brief Real Widgets actions, async startup failure and orderly close.
 */
#include <QAbstractButton>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDialog>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QPoint>
#include <QPushButton>
#include <QSlider>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QTest>
#include <QWidget>
#include <fstream>
#include "rtc_client/application/media_mode.h"
#include "rtc_client/frontend/connection_settings.h"
#include "rtc_client/frontend/session_host.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/platform/termination.h"
#include "rtc_client/ui/keyboard_application.h"
#include "rtc_client/ui/window.h"
#include "test.h"
int main(int argc, char** argv) {
  auto termination = rtc_client::platform::TerminationSource::Create();
  auto identity_provider = rtc_client::identity::DevelopmentIdentity::Create();
  rtc_client::ui::KeyboardApplication application(argc, argv);
  return TestMain([&] {
    CHECK(termination && identity_provider);
    auto session =
        rtc_client::frontend::FrontendSession::Create(*identity_provider);
    CHECK(session);
    QCommandLineParser arguments;
    for (const auto& name : {"config", "uid", "room", "display"}) {
      arguments.addOption(QCommandLineOption(name, name, "value"));
    }
    arguments.addOption(
        QCommandLineOption("development-auth", "development-auth"));
    arguments.addOption(
        QCommandLineOption("allow-insecure-development", "development"));
    arguments.addOption(QCommandLineOption("audio-diagnostics", "diagnostics"));
    CHECK(arguments.parse({"test", "--development-auth"}));
    auto window =
        rtc_client::ui::CreateClientWindow(*session, *termination, arguments);
    window->show();
    CHECK(window->isFullScreen());
    auto* config = window->findChild<QLineEdit*>("config");
    auto* uid = window->findChild<QLineEdit*>("uid");
    auto* room = window->findChild<QLineEdit*>("room");
    auto* join = window->findChild<QPushButton*>("join");
    auto* leave = window->findChild<QAbstractButton*>("leave");
    auto* status = window->findChild<QLabel*>("status");
    auto* authentication = window->findChild<QCheckBox*>("development-auth");
    CHECK(config && uid && room && join && leave && status);
    // The default launch does not enable audio diagnostics. The actual window
    // timer must still synchronize the device dialog (not a direct unit call).
    auto* devices_dialog = window->findChild<QDialog*>("DeviceSettingsDialog");
    CHECK(devices_dialog);
    auto* device_gain =
        devices_dialog->findChild<QSlider*>("device-runtime-gain");
    auto* device_default =
        devices_dialog->findChild<QSlider*>("device-default-gain");
    auto* room_gain = window->findChild<QSlider*>("gain");
    auto* saved_gain = window->findChild<QSlider*>("saved-gain");
    CHECK(device_gain && device_default && room_gain && saved_gain);
    QTest::qWait(70);
    CHECK(device_gain->value() == 25 && device_default->value() == 25);
    room_gain->setValue(41);
    QTest::qWait(70);
    CHECK(device_gain->value() == 41);
    room_gain->setValue(25);
    QTest::qWait(70);
    CHECK(device_gain->value() == room_gain->value() &&
          device_default->value() == saved_gain->value());
    CHECK(authentication && authentication->isChecked());
    auto* pages = window->findChild<QStackedWidget*>("workspace-pages");
    CHECK(pages && pages->count() == 2);
    pages->setCurrentIndex(0);
    auto* auth_mode = window->findChild<QComboBox*>("authentication");
    auto* token = window->findChild<QLineEdit*>("manual-token");
    auto* mic = window->findChild<QComboBox*>("microphone-device");
    CHECK(auth_mode && token && mic && !mic->isEnabled());
    auto* preference = window->findChild<QComboBox*>("media-preference");
    CHECK(preference && preference->count() == 2);
    auto* preference_model =
        qobject_cast<QStandardItemModel*>(preference->model());
    CHECK(preference_model && preference_model->item(0)->isEnabled() &&
          preference_model->item(1)->isEnabled());
    CHECK(preference->findData(2) == -1);
    CHECK(token->echoMode() == QLineEdit::Password);
    auth_mode->setCurrentIndex(1);
    QTest::qWait(60);
    CHECK(!join->isEnabled() && token->isVisible());
    token->setText("not-a-valid-token");
    auth_mode->setCurrentIndex(0);
    QTest::qWait(60);
    CHECK(token->text().isEmpty() && authentication->isChecked() &&
          join->isEnabled());
    config->setText("/nonexistent/rtc-config.json");
    uid->setText("fixture-user");
    room->setText("fixture-roo");
    QTest::mouseClick(room, Qt::LeftButton);
    room->setCursorPosition(room->text().size());
    auto* key = window->findChild<QPushButton*>("keyboard-key-m");
    CHECK(key && key->isVisible());
    QTest::mouseClick(key, Qt::LeftButton);
    CHECK(room->text() == "fixture-room");
    CHECK(join->isEnabled() && !leave->isEnabled());
    pages->setCurrentIndex(0);
    QTest::mouseClick(join, Qt::LeftButton);
    QElapsedTimer deadline;
    deadline.start();
    while (session->snapshot().phase !=
           rtc_client::frontend::FrontendPhase::kFinished) {
      CHECK(deadline.elapsed() < 2000);
      QTest::qWait(10);
    }
    QTest::qWait(100);
    CHECK(session->snapshot().startup_error == 1 && join->isEnabled());
    CHECK(status->text().contains(QString::fromUtf8("启动错误：1")));
    window->resize(1440, 900);
    CHECK(window->grab().save("qt-window-test.png"));
    QTemporaryDir directory;
    CHECK(directory.isValid());
    const auto filename = (directory.path() + "/client.json").toStdString();
    {
      std::ofstream file(filename);
      file
          << R"({"schema_version":1,"endpoint":"wss://example.com/talk/v1/ws","tick_ms":37})";
    }
    pages->setCurrentIndex(0);
    config->setText(QString::fromStdString(filename));
    auto* load = window->findChild<QPushButton*>("load-config");
    auto* save = window->findChild<QPushButton*>("save-config");
    auto* endpoint = window->findChild<QLineEdit*>("endpoint");
    auto* ca = window->findChild<QLineEdit*>("ca-file");
    auto* message = window->findChild<QLabel*>("config-message");
    CHECK(load && save && endpoint && ca && message);
    auto await = [&](const QString& text) {
      deadline.restart();
      while (!message->text().contains(text)) {
        CHECK(deadline.elapsed() < 3000);
        QTest::qWait(10);
      }
    };
    CHECK(!save->isEnabled());
    load->click();
    CHECK(!load->isEnabled() && !config->isEnabled());
    await(QStringLiteral("配置已读取"));
    CHECK(endpoint->text() == "wss://example.com/talk/v1/ws");
    ca->setText("/tmp/custom-ca.pem");
    deadline.restart();
    while (join->isEnabled()) {
      CHECK(deadline.elapsed() < 1000);
      QTest::qWait(10);
    }
    save->click();
    await(QStringLiteral("配置已保存"));
    CHECK(rtc_client::frontend::ReadConnectionSettings(filename, false)
              .settings.ca_file == "/tmp/custom-ca.pem");
    endpoint->setText("http://invalid");
    save->click();
    await(QStringLiteral("配置无效"));
    CHECK(rtc_client::frontend::ReadConnectionSettings(filename, false)
              .settings.endpoint == "wss://example.com/talk/v1/ws");

    auto* refresh = window->findChild<QPushButton*>("refresh-devices");
    auto* devices_message = window->findChild<QLabel*>("devices-message");
    CHECK(refresh && devices_message);
    refresh->click();
    CHECK(!config->isEnabled() || !refresh->isEnabled());
    deadline.restart();
    while (!refresh->isEnabled()) {
      CHECK(deadline.elapsed() < 3000);
      QTest::qWait(10);
    }
#if defined(RTC_TEST_NO_AUDIO)
    CHECK(devices_message->text().contains(
        QStringLiteral("当前无法列出播放设备")));
#endif
    auto* new_config = window->findChild<QPushButton*>("new-config");
    auto* receive = window->findChild<QCheckBox*>("receive-audio");
    CHECK(new_config && receive);
    new_config->click();
    CHECK(config->text().isEmpty() && endpoint->isEnabled());
    const auto created = filename + ".new";
    config->setText(QString::fromStdString(created));
    endpoint->setText("wss://new.example.com/talk/v1/ws");
    receive->setChecked(false);
    save->click();
    await(QStringLiteral("配置已保存"));
    CHECK(rtc_client::frontend::ReadConnectionSettings(created, false)
              .settings.endpoint == "wss://new.example.com/talk/v1/ws");
    new_config->click();
    config->setText(QString::fromStdString(created));
    endpoint->setText("wss://overwrite.example.com/talk/v1/ws");
    receive->setChecked(false);
    save->click();
    await(QStringLiteral("文件已存在"));
    CHECK(rtc_client::frontend::ReadConnectionSettings(created, false)
              .settings.endpoint == "wss://new.example.com/talk/v1/ws");
    load->click();
    window->close();
    deadline.restart();
    while (window->isVisible()) {
      CHECK(deadline.elapsed() < 2000);
      QTest::qWait(10);
    }
    CHECK(session->snapshot().closed);
  });
}
