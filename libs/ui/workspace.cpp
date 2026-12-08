// Copyright (c) 2026 rtc-rk-win contributors.
/** @file workspace.cpp
 *  @brief Windows PrejoinPage/RoomPage layout adapted to the RK frontend port.
 */
#include "workspace.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>
#include "desktop/control_button.h"
#include "desktop/icon_button.h"
#include "desktop/segmented_control.h"
#include "desktop/theme.h"
#include "prejoin_page.h"
#include "room_page.h"
namespace rtc_client::ui {
namespace {
QLabel* Text(QWidget* owner, const QString& text = {},
             const QString& name = {}) {
  auto* label = new QLabel(text, owner);
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText);
  label->setObjectName(name);
  return label;
}
}  // namespace
Workspace CreateWorkspace(QWidget* owner, const QCommandLineParser& arguments) {
  theme::Apply(*qApp);
  Workspace view{};
  owner->setObjectName("AppWindow");
  owner->setAttribute(Qt::WA_StyledBackground, true);
  owner->setStyleSheet("QWidget#AppWindow { background:#0b0d10; }");
  auto* root = new QVBoxLayout(owner);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);
  auto* header = new QFrame(owner);
  header->setObjectName("AppHeader");
  auto* header_layout = new QHBoxLayout(header);
  header_layout->setContentsMargins(22, 10, 22, 10);
  auto* brand = Text(header, "RT", "BrandMark");
  brand->setAlignment(Qt::AlignCenter);
  brand->setFixedSize(42, 42);
  header_layout->addWidget(brand);
  auto* titles = new QVBoxLayout;
  titles->addWidget(Text(header, "RTC Talk", "AppName"));
  titles->addWidget(Text(header, QStringLiteral("RK 客户端"), "AppSubtitle"));
  header_layout->addLayout(titles);
  header_layout->addStretch();
  view.summary = Text(header, {}, "session-summary");
  view.summary->setMaximumWidth(320);
  header_layout->addWidget(view.summary);
  view.quit = theme::Button(QStringLiteral("退出客户端"), "ghost", header);
  view.quit->setObjectName("quit");
  header_layout->addWidget(view.quit);
  root->addWidget(header);
  view.pages = new QStackedWidget(owner);
  view.pages->setObjectName("workspace-pages");
  root->addWidget(view.pages, 1);

  BuildPrejoinPage(view, owner, arguments);

  BuildRoomPage(view);
  return view;
}
}  // namespace rtc_client::ui
