// Copyright (c) 2026 rtc-rk-win contributors.
/** @file playback_selector_test.cpp
 *  @brief Explicit selection, duplicate rejection and non-substitution of
 * config.
 */
#include "playback_selector.h"
#include <QApplication>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTest>
#include <QWidget>
#include "workspace.h"
#include "test.h"
int main(int argc, char** argv) {
  QApplication application(argc, argv);
  return TestMain([&] {
    QCommandLineParser arguments;
    for (const auto& name : {"config", "uid", "room", "display"}) {
      arguments.addOption(QCommandLineOption(name, name, "value"));
    }
    arguments.addOption(QCommandLineOption("development-auth", "development"));
    CHECK(arguments.parse({"test"}));
    QWidget owner;
    auto view = rtc_client::ui::CreateWorkspace(&owner, arguments);
    auto inventory = [] {
      rtc_client::frontend::PlaybackInventory result;
      result.unavailable_entries = 1;
      result.devices = {{"one", "Speaker A"},
                        {"two", "Speaker B"},
                        {"ambiguous", "Alias1"},
                        {"ambiguous", "Alias2"},
                        {"default", "Default"}};
      return result;
    };
    rtc_client::ui::PlaybackSelector selector(&owner, view, inventory);
    view.output_identity->setText("disconnected-device");
    selector.SetEnabled(true, true);
    view.refresh_devices->click();
    CHECK(selector.busy() && !view.refresh_devices->isEnabled());
    QElapsedTimer deadline;
    deadline.start();
    while (selector.busy()) {
      CHECK(deadline.elapsed() < 2000);
      selector.Poll();
      QTest::qWait(1);
    }
    CHECK(view.output_identity->text() == "disconnected-device");
    CHECK(view.playback_devices->count() == 3 &&
          view.playback_devices->currentIndex() == 0);
    CHECK(view.playback_devices->itemData(1).toString() == "one");
    view.playback_devices->setCurrentIndex(2);
    CHECK(view.output_identity->text() == "disconnected-device");
    CHECK(QMetaObject::invokeMethod(view.playback_devices, "activated",
                                    Q_ARG(int, 2)));
    CHECK(view.output_identity->text() == "two");
    view.output_identity->setText("one");
    CHECK(view.playback_devices->currentIndex() == 1);
    selector.SetEnabled(false, false);
    CHECK(!view.refresh_devices->isEnabled() &&
          !view.playback_devices->isEnabled());
  });
}
