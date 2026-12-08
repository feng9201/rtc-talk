// Copyright (c) 2026 rtc-rk-win contributors.
/** @file main.cpp
 *  @brief Independent demo drives actual Widgets; no duplicate session logic.
 */
#include <QApplication>
#include <QCheckBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QElapsedTimer>
#include <QPoint>
#include <QPushButton>
#include <QSpinBox>
#include <QString>
#include <QTest>
#include <QTimer>
#include <QWidget>
#include <iostream>
#include "rtc_client/client_gateway/session_runtime.h"
#include "rtc_client/frontend/session_host.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/logging/logger.h"
#include "rtc_client/platform/termination.h"
#include "rtc_client/ui/window.h"

int main(int argc, char** argv) {
  auto termination = rtc_client::platform::TerminationSource::Create();
  auto identity_provider = rtc_client::identity::DevelopmentIdentity::Create();
  if (!termination || !identity_provider) {
    return 2;
  }
  QApplication application(argc, argv);
  QCommandLineParser arguments;
  for (const auto& name : {"config", "uid", "room", "display", "log"}) {
    arguments.addOption(QCommandLineOption(name, name, "value"));
  }
  arguments.addOption(
      QCommandLineOption("development-auth", "explicit development auth"));
  arguments.addOption(
      QCommandLineOption("allow-insecure-development", "explicit HTTP/WS"));
  arguments.addOption(
      QCommandLineOption("exercise-gain", "Click gain 0 then 25 percent"));
  arguments.addOption(QCommandLineOption("exercise-lifecycle",
                                         "Exercise gain, leave and rejoin"));
  arguments.process(application);
  rtc_client::logging::Runtime log(arguments.value("log").toStdString());
  auto session =
      rtc_client::frontend::FrontendSession::Create(*identity_provider);
  if (!log.healthy() || !session) {
    return 2;
  }
  auto window =
      rtc_client::ui::CreateClientWindow(*session, *termination, arguments);
  window->show();
  bool joined = false;
  bool failed = false;
  const bool exercise_gain =
      arguments.isSet("exercise-gain") || arguments.isSet("exercise-lifecycle");
  int stage = 0;
  QElapsedTimer stage_time;
  auto click_gain = [&](int percent) {
    auto* spin = window->findChild<QSpinBox*>("gain");
    auto* apply = window->findChild<QPushButton*>("apply-gain");
    if (!spin || !apply || !apply->isEnabled()) {
      return false;
    }
    spin->setValue(percent);
    QTest::mouseClick(apply, Qt::LeftButton);
    return true;
  };
  QElapsedTimer deadline;
  deadline.start();
  QTimer monitor;
  QObject::connect(&monitor, &QTimer::timeout, window.get(), [&] {
    const auto state = session->snapshot();
    if (!joined && state.session.phase ==
                       rtc_client::client_gateway::RuntimePhase::kRunning) {
      joined = true;
      window->grab().save("joined.png");
      std::cout << "joined-via-widgets\n" << std::flush;
      if (exercise_gain) {
        stage = 1;
        stage_time.start();
      }
    }
    if (stage == 1 && stage_time.elapsed() >= 5000) {
      if (!click_gain(0)) {
        failed = true;
        window->close();
      } else {
        stage = 2;
        stage_time.restart();
      }
    } else if (stage == 2 && !state.session.gain_pending &&
               state.session.applied_gain == 0.0) {
      std::cout << "gain-applied-0\n" << std::flush;
      stage = 3;
      stage_time.restart();
    } else if (stage == 3 && stage_time.elapsed() >= 30000) {
      if (!click_gain(25)) {
        failed = true;
        window->close();
      } else {
        stage = 4;
        stage_time.restart();
      }
    } else if (stage == 4 && !state.session.gain_pending &&
               state.session.applied_gain == 0.25) {
      std::cout << "gain-applied-25\n" << std::flush;
      window->grab().save("gain-restored.png");
      stage = 5;
      stage_time.restart();
    } else if (stage == 5 && stage_time.elapsed() >= 15000 &&
               arguments.isSet("exercise-lifecycle")) {
      auto* leave = window->findChild<QPushButton*>("leave");
      if (!leave || !leave->isEnabled()) {
        failed = true;
        window->close();
      } else {
        QTest::mouseClick(leave, Qt::LeftButton);
        stage = 6;
        stage_time.restart();
      }
    } else if (stage == 6 &&
               state.phase == rtc_client::frontend::FrontendPhase::kFinished) {
      if (!state.audio.resources_closed || !state.session.transport_closed ||
          state.session.cleanup_error) {
        failed = true;
        window->close();
      } else {
        std::cout << "left-via-widgets\n" << std::flush;
        stage = 7;
        stage_time.restart();
      }
    } else if (stage == 7 && stage_time.elapsed() >= 2000) {
      auto* join = window->findChild<QPushButton*>("join");
      if (!join || !join->isEnabled()) {
        failed = true;
        window->close();
      } else {
        QTest::mouseClick(join, Qt::LeftButton);
        stage = 8;
        stage_time.restart();
      }
    } else if (stage == 8 && state.generation == 2 &&
               state.session.phase ==
                   rtc_client::client_gateway::RuntimePhase::kRunning) {
      std::cout << "rejoined-via-widgets\n" << std::flush;
      window->grab().save("rejoined.png");
      stage = 9;
    }
    if ((stage == 2 || stage == 4 || stage == 6 || stage == 8) &&
        stage_time.elapsed() > 20000) {
      failed = true;
      window->close();
    }
    if (state.session.gain_error) {
      failed = true;
      window->close();
    }
    if ((!joined && deadline.elapsed() > 30000) || state.startup_error ||
        state.session.phase ==
            rtc_client::client_gateway::RuntimePhase::kFailed) {
      failed = true;
      window->close();
    }
  });
  monitor.start(100);
  QTimer::singleShot(100, window.get(), [&] {
    auto* authentication = window->findChild<QCheckBox*>("development-auth");
    auto* join = window->findChild<QPushButton*>("join");
    if (!authentication || !join) {
      failed = true;
      window->close();
      return;
    }
    if (!authentication->isChecked()) {
      QTest::mouseClick(authentication, Qt::LeftButton, Qt::NoModifier,
                        QPoint(8, authentication->height() / 2));
    }
    if (!authentication->isChecked() || !join->isEnabled()) {
      failed = true;
      window->close();
      return;
    }
    std::cout << "dev-token-checked\n" << std::flush;
    QTest::mouseClick(join, Qt::LeftButton);
  });
  application.exec();
  session->Close();
  const auto final_state = session->snapshot();
  window.reset();
  session.reset();
  return joined && !failed && !final_state.startup_error &&
                 !final_state.session.error &&
                 !final_state.session.cleanup_error &&
                 final_state.session.transport_closed &&
                 final_state.audio.resources_closed
             ? 0
             : 2;
}
