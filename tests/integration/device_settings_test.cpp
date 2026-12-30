// Copyright (c) 2026 rtc-rk-win contributors.
/** @file device_settings_test.cpp
 *  @brief Shared draft, live-volume admission, missing inventory and errors.
 */
#include "device_settings.h"
#include <QApplication>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QVariant>
#include <QWidget>
#include "test.h"
int main(int argc, char** argv) {
  QApplication application(argc, argv);
  return TestMain([&] {
    QCommandLineParser arguments;
    for (const auto& name : {"config", "uid", "room", "display"})
      arguments.addOption(QCommandLineOption(name, name, "value"));
    arguments.addOption(QCommandLineOption("development-auth", "development"));
    arguments.addOption(
        QCommandLineOption("allow-insecure-development", "development"));
    CHECK(arguments.parse({"test"}));
    QWidget owner;
    auto view = rtc_client::ui::CreateWorkspace(&owner, arguments);
    rtc_client::ui::DeviceSettings settings(&owner, view);
    auto* dialog = owner.findChild<QDialog*>("DeviceSettingsDialog");
    CHECK(dialog);
    auto* devices = dialog->findChild<QComboBox*>("device-saved-output");
    auto* saved = dialog->findChild<QSlider*>("device-default-gain");
    auto* live = dialog->findChild<QSlider*>("device-runtime-gain");
    auto* apply = dialog->findChild<QPushButton*>("device-apply-gain");
    auto* save = dialog->findChild<QPushButton*>("device-save");
    auto* notice = dialog->findChild<QLabel*>("device-notice");
    CHECK(devices && saved && live && apply && save && notice);
    view.prejoin_device_settings->click();
    application.processEvents();
    CHECK(dialog->isVisible());
    dialog->hide();
    view.playback_devices->clear();
    view.playback_devices->addItem("choose");
    view.playback_devices->addItem("Speaker A", "stable-A");
    view.playback_devices->setProperty("inventory-valid", true);
    view.output_identity->setText("missing-device");
    view.gain->setEnabled(false);
    view.apply_gain->setEnabled(false);
    rtc_client::frontend::FrontendSnapshot state;
    settings.Refresh(state, false, false);
    CHECK(notice->text().contains(QStringLiteral("不会自动替换")));
    state.capture.configured = state.capture.recording = 1;
    state.capture.hardware_rate = state.capture.normalized_rate = 48000;
    state.capture.hardware_channels = 2;
    state.capture.hardware_bits = 32;
    state.capture.normalized_channels = 1;
    state.capture.normalized_bits = 16;
    state.capture_identity = "hw:CARD=rockchipes83111,DEV=0";
    settings.Refresh(state, false, false);
    const auto* capture_status =
        dialog->findChild<QLabel*>("device-capture-status");
    CHECK(capture_status &&
          capture_status->text().contains(QStringLiteral("正在本地采集")) &&
          capture_status->text().contains(QStringLiteral("未发送")));
    state.capture.error = 3;
    settings.Refresh(state, false, false);
    CHECK(capture_status->text().contains(QStringLiteral("格式不匹配")));
    state.capture = {};

    CHECK(view.output_identity->text() == "missing-device" &&
          devices->currentIndex() == 0);
    CHECK(!live->isEnabled() && !save->isEnabled());
    CHECK(QMetaObject::invokeMethod(devices, "activated", Q_ARG(int, 1)));
    CHECK(view.output_identity->text() == "stable-A");
    saved->setValue(37);
    CHECK(view.saved_gain->value() == 37);
    state.phase = rtc_client::frontend::FrontendPhase::kSession;
    state.session.phase = rtc_client::client_gateway::RuntimePhase::kRunning;
    state.audio.enabled = state.audio.playing = 1;
    state.audio.resources_closed = 0;
    state.output_identity = "stable-A";
    state.output_gain = 0.25;
    view.playback_devices->setEnabled(false);
    view.saved_gain->setEnabled(false);
    view.save_preferences->setEnabled(false);
    view.gain->setEnabled(true);
    view.apply_gain->setEnabled(true);
    settings.Refresh(state, false, true);
    CHECK(!devices->isEnabled() && !saved->isEnabled() && !save->isEnabled());
    CHECK(live->isEnabled());
    int applied = 0;
    QObject::connect(view.apply_gain, &QPushButton::clicked,
                     [&] { ++applied; });
    live->setValue(42);
    CHECK(view.gain->value() == 42 && applied == 0);
    apply->click();
    CHECK(applied == 1);
    view.config_message->setText(QStringLiteral("保存失败，原文件未更改"));
    settings.Refresh(state, false, true);
    CHECK(dialog->findChild<QLabel*>("device-save-result")
              ->text()
              .contains(QStringLiteral("保存失败")));
    settings.Refresh(state, true, true);
    CHECK(!live->isEnabled() && !apply->isEnabled() && !save->isEnabled());
  });
}
