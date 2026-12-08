// Copyright (c) 2026 rtc-rk-win contributors.
/** @file argument_encoding_test.cpp
 *  @brief Reproduce ASCII locale loss, then verify actual Qt argv parsing.
 */
#include "argument_encoding.h"
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QCoreApplication>
#include <QString>
#include "test.h"
int main() {
  return TestMain([] {
    char name[] = "encoding-test";
    char option[] = "--display";
    char display[] = "RK 终端";
    char* arguments[] = {name, option, display, nullptr};
    int count = 3;
    QTextCodec::setCodecForLocale(QTextCodec::codecForName("US-ASCII"));
    CHECK(QString::fromLocal8Bit(display) != QString::fromUtf8(display));
    rtc_client::ui::ConfigureUtf8Arguments();
    QCoreApplication application(count, arguments);
    QCommandLineParser parser;
    parser.addOption(QCommandLineOption("display", "Display name", "name"));
    CHECK(parser.parse(application.arguments()));
    CHECK(parser.value("display") == QStringLiteral("RK 终端"));
  });
}
