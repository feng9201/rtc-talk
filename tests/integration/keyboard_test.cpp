// Copyright (c) 2026 rtc-rk-win contributors.
/** @file keyboard_test.cpp
 *  @brief Product keyboard selection, validators and target lifetime.
 */
#include <QIntValidator>
#include <QLineEdit>
#include <QPushButton>
#include <QTest>
#include <QWidget>
#include "rtc_client/ui/keyboard_application.h"
#include "test.h"
int main(int argc, char** argv) {
  rtc_client::ui::KeyboardApplication application(argc, argv);
  if (argc > 1) {
    application.SetKeyboardDictionary(QString::fromLocal8Bit(argv[1]));
  }
  return TestMain([&] {
    QWidget window;
    window.resize(1024, 768);
    QLineEdit first(&window), second(&window);
    first.setGeometry(20, 20, 300, 40);
    second.setGeometry(400, 20, 300, 40);
    window.show();
    application.processEvents();
    auto click = [&](const QString& name) {
      auto* button = window.findChild<QPushButton*>(name);
      CHECK(button && button->isVisible() && button->isEnabled());
      QTest::mouseClick(button, Qt::LeftButton);
    };
    QTest::mouseClick(&first, Qt::LeftButton);
    first.setText("abcd");
    first.setSelection(1, 2);
    click("keyboard-key-x");
    CHECK(first.text() == "axd");
    click("keyboard-backspace");
    CHECK(first.text() == "ad");
    if (argc > 1) {
      first.clear();
      click("keyboard-language");
      for (const auto character : QString("nihao")) {
        click("keyboard-key-" + QString(character));
      }
      auto* candidate = window.findChild<QPushButton*>("keyboard-candidate-0");
      CHECK(candidate && candidate->isEnabled() &&
            !candidate->text().isEmpty());
      const auto expected = candidate->text();
      CHECK(expected.at(0).unicode() > 127);
      click("keyboard-candidate-0");
      CHECK(first.text() == expected);
      click("keyboard-language");
      first.setText("ad");
    }
    QTest::mouseClick(&second, Qt::LeftButton);
    application.sendPostedEvents(nullptr, QEvent::DeferredDelete);
    click("keyboard-key-z");
    CHECK(second.text() == "z" && first.text() == "ad");
    second.setReadOnly(true);
    application.processEvents();
    QTest::mouseClick(&first, Qt::LeftButton);
    application.sendPostedEvents(nullptr, QEvent::DeferredDelete);
    first.setText("");
    first.setProperty("Number", true);
    QTest::mouseClick(&window, Qt::LeftButton, Qt::NoModifier,
                      QPoint(950, 700));
    application.sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QIntValidator validator(0, 99);
    first.setValidator(&validator);
    QTest::mouseClick(&first, Qt::LeftButton);
    click("keyboard-key-1");
    click("keyboard-key-.");
    CHECK(first.text() == "1");
    auto* temporary = new QLineEdit(&window);
    temporary->setGeometry(20, 80, 300, 40);
    temporary->show();
    QTest::mouseClick(temporary, Qt::LeftButton);
    delete temporary;
    application.processEvents();
    application.sendPostedEvents(nullptr, QEvent::DeferredDelete);
    CHECK(!window.findChild<QWidget*>("virtual-keyboard"));
  });
}
