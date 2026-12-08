// Copyright (c) 2026 rtc-rk-win contributors.
/** @file member_row.cpp
 *  @brief Adapted from rtc-win MemberRow, without permission/menu operations.
 */
#include "member_row.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QProgressBar>
#include <QSizePolicy>
#include <QStringList>
#include <QStyle>
#include <QVBoxLayout>
#include <QVariant>
#include "desktop/theme.h"
namespace rtc_client::ui {
QFrame* CreateMemberRow(QWidget* parent) {
  auto* row = new QFrame(parent);
  row->setObjectName("MemberRow");
  row->setMinimumHeight(88);
  auto* layout = new QHBoxLayout(row);
  layout->setContentsMargins(12, 10, 12, 10);
  layout->setSpacing(10);
  auto* avatar = new QLabel(row);
  avatar->setObjectName("member-avatar");
  avatar->setFixedSize(38, 38);
  avatar->setAlignment(Qt::AlignCenter);
  avatar->setStyleSheet(
      "background:#223746;border-radius:19px;color:#cae2f1;"
      "font-size:16px;font-weight:700;");
  layout->addWidget(avatar);
  auto* text = new QVBoxLayout;
  text->setSpacing(4);
  auto* title = new QHBoxLayout;
  auto* name = new QLabel(row);
  name->setObjectName("member-name");
  name->setTextFormat(Qt::PlainText);
  name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
  name->setStyleSheet("font-weight:700;color:#d8e8f4;");
  title->addWidget(name, 1);
  auto* role = new QLabel(row);
  role->setObjectName("Pill");
  role->setProperty("tone", "accent");
  role->setText(QStringLiteral("主持人"));
  role->hide();
  title->addWidget(role);
  text->addLayout(title);
  auto* status = new QLabel(row);
  status->setObjectName("member-state");
  status->setTextFormat(Qt::PlainText);
  status->setWordWrap(true);
  status->setStyleSheet("color:#83a8bf;font-size:12px;");
  text->addWidget(status);
  auto* level = new QProgressBar(row);
  level->setObjectName("MemberLevel");
  level->setRange(0, 100);
  level->setTextVisible(false);
  level->setFixedHeight(3);
  text->addWidget(level);
  layout->addLayout(text, 1);
  return row;
}
void UpdateMemberRow(QFrame* row, const application::RoomMember& member,
                     bool self) {
  auto name = QString::fromStdString(member.display.empty() ? member.uid
                                                            : member.display);
  row->findChild<QLabel*>("member-avatar")->setText(theme::AvatarText(name));
  if (self)
    name += QStringLiteral("（我）");
  auto* title = row->findChild<QLabel*>("member-name");
  title->setText(name);
  title->setToolTip(name);
  row->findChild<QLabel*>("Pill")->setVisible(member.role == "host");
  QStringList parts;
  parts << (!member.muted ? QStringLiteral("麦克风待同步")
                          : *member.muted ? QStringLiteral("闭麦")
                                          : QStringLiteral("麦克风"));
  parts << (!member.camera ? QStringLiteral("视频待同步")
                           : *member.camera ? QStringLiteral("视频开")
                                            : QStringLiteral("视频关"));
  if (member.screen && *member.screen)
    parts << QStringLiteral("共享中");
  if (member.speaking.value_or(false))
    parts << QStringLiteral("发言中");
  row->findChild<QLabel*>("member-state")
      ->setText(parts.join(QStringLiteral(" · ")));
  auto* level = row->findChild<QProgressBar*>("MemberLevel");
  level->setValue(member.audio_level
                      ? qBound(0, qRound(*member.audio_level * 100), 100)
                      : 0);
  level->setEnabled(member.audio_level.has_value());
  level->setToolTip(member.audio_level ? QStringLiteral("房间音量状态")
                                       : QStringLiteral("未收到近期音量状态"));
  const bool speaking =
      member.speaking.value_or(false) || member.audio_level.value_or(0) > 0.05;
  if (row->property("speaking").toBool() != speaking) {
    row->setProperty("speaking", speaking);
    row->style()->unpolish(row);
    row->style()->polish(row);
    row->update();
  }
}
}  // namespace rtc_client::ui
