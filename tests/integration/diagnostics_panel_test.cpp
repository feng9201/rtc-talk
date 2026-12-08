// Copyright (c) 2026 rtc-rk-win contributors.
/** @file diagnostics_panel_test.cpp
 *  @brief Real chooser cancellation, asynchronous export and shutdown
 * admission.
 */
#include "diagnostics_panel.h"
#include <QApplication>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QFile>
#include <QFileDialog>
#include <QLabel>
#include <QPushButton>
#include <QTemporaryDir>
#include <QThread>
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
    rtc_client::ui::DiagnosticsPanel panel(&owner, view);
    rtc_client::frontend::FrontendSnapshot state;
    state.output_identity = "secret-device";
    state.video.enabled = 1;
    panel.Refresh(state, false);
    auto* video = owner.findChild<QLabel*>("diagnostics-video");
    auto* button = owner.findChild<QPushButton*>("diagnostics-export");
    auto* chooser = owner.findChild<QFileDialog*>("DiagnosticExportChooser");
    CHECK(video && button && chooser);
    CHECK(video->text().contains(QStringLiteral("不可用")));
    chooser->setOption(QFileDialog::DontUseNativeDialog, true);
    button->click();
    CHECK(panel.busy());
    panel.Refresh(state, true);
    CHECK(!panel.busy() && !button->isEnabled());
    panel.Refresh(state, false);
    QTemporaryDir directory;
    CHECK(directory.isValid());
    button->click();
    chooser->setDirectory(directory.path());
    const auto filename = directory.filePath("report.json");
    chooser->selectFile(filename);
    CHECK(QMetaObject::invokeMethod(chooser, "accept", Qt::DirectConnection));
    for (int i = 0; i < 200 && panel.busy(); ++i) {
      application.processEvents();
      QThread::msleep(5);
      panel.Refresh(state, false);
    }
    CHECK(!panel.busy());
    QFile file(filename);
    CHECK(file.open(QIODevice::ReadOnly));
    const auto contents = file.readAll();
    CHECK(contents.contains("schema_version"));
    CHECK(!contents.contains("secret-device"));
    CHECK(owner.findChild<QLabel*>("diagnostics-export-result")
              ->text()
              .contains(QStringLiteral("已导出")));
  });
}
