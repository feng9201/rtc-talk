// Copyright (c) 2026 rtc-rk-win contributors.
/** @file room_page.cpp
 *  @brief Windows-derived room view aligned with HTML V1.1.
 */
#include "room_page.h"
#include <QAbstractButton>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QVariant>
#include "desktop/control_button.h"
#include "desktop/icon_button.h"
#include "desktop/segmented_control.h"
#include "desktop/theme.h"
namespace rtc_client::ui {
namespace {
QLabel* Text(QWidget* owner, const QString& text = {},
             const QString& name = {}) {
  auto* label = new QLabel(text, owner);
  label->setObjectName(name);
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText);
  return label;
}
QAbstractButton* Control(QWidget* parent, QHBoxLayout* layout, theme::Icon icon,
                         const QString& text, const QString& name) {
  auto* control = new ControlButton(icon, text, parent);
  control->button()->setObjectName(name);
  layout->addWidget(control);
  return control->button();
}
}  // namespace
void BuildRoomPage(Workspace& view) {
  // Windows RoomPage: header / stage / controls, with a fixed right sidebar.
  auto* room = new QWidget(view.pages);
  room->setObjectName("RoomPage");
  view.pages->addWidget(room);
  room->setAttribute(Qt::WA_StyledBackground, true);
  auto* room_layout = new QHBoxLayout(room);
  room_layout->setContentsMargins(0, 0, 0, 0);
  room_layout->setSpacing(0);
  auto* main = new QWidget(room);
  main->setObjectName("RoomMain");
  main->setAttribute(Qt::WA_StyledBackground, true);
  auto* main_layout = new QVBoxLayout(main);
  main_layout->setContentsMargins(0, 0, 0, 0);
  main_layout->setSpacing(0);
  room_layout->addWidget(main, 1);
  auto* room_header = new QFrame(main);
  room_header->setObjectName("RoomHeader");
  auto* room_header_layout = new QHBoxLayout(room_header);
  room_header_layout->setContentsMargins(22, 14, 22, 14);
  view.room_title =
      Text(room_header, QStringLiteral("尚未加入房间"), "RoomTitle");
  room_header_layout->addWidget(view.room_title, 1);
  view.retry = new QPushButton(QStringLiteral("立即重试"), room_header);
  view.retry->setObjectName("RetryConnection");
  view.retry->hide();
  room_header_layout->addWidget(view.retry);
  view.media_mode =
      Text(room_header, QStringLiteral("媒体模式：未协商"), "media-mode");
  room_header_layout->addWidget(view.media_mode);
  view.members_summary =
      Text(room_header, QStringLiteral("等待成员同步"), "members-summary");
  room_header_layout->addWidget(view.members_summary);
  main_layout->addWidget(room_header);
  auto* stage_bar = new QFrame(main);
  stage_bar->setObjectName("StageBar");
  auto* stage_controls = new QHBoxLayout(stage_bar);
  stage_controls->setContentsMargins(12, 4, 12, 4);
  view.stage_filter = new SegmentedControl(true, stage_bar);
  view.stage_filter->setObjectName("stage-filter");
  view.stage_filter->AddItem("all", QStringLiteral("全部成员"));
  view.stage_filter->AddItem("video", QStringLiteral("仅视频成员"));
  stage_controls->addWidget(view.stage_filter);
  stage_controls->addStretch();
  view.stage_layout = new SegmentedControl(true, stage_bar);
  view.stage_layout->setObjectName("stage-layout");
  view.stage_layout->AddItem("grid", QStringLiteral("宫格"));
  view.stage_layout->AddItem("focus", QStringLiteral("聚焦"));
  view.stage_layout->setToolTip(
      QStringLiteral("点击选择画面，双击聚焦；共享期间优先显示共享"));
  stage_controls->addWidget(view.stage_layout);
  main_layout->addWidget(stage_bar);

  auto* stage = new QWidget(main);
  stage->setObjectName("RoomStage");
  auto* stage_layout = new QVBoxLayout(stage);
  view.stage_hint =
      Text(stage, QStringLiteral("房间成员 · 视频接收尚未接入"), "Hint");
  stage_layout->addWidget(view.stage_hint);
  auto* stage_scroll = new QScrollArea(stage);
  stage_scroll->setWidgetResizable(true);
  auto* stage_content = new QWidget(stage_scroll);
  view.stage = new QGridLayout(stage_content);
  view.stage->setSpacing(12);
  for (auto* control : {view.stage_filter, view.stage_layout})
    QObject::connect(control, &SegmentedControl::CurrentIdChanged,
                     stage_content, [stage_content] {
                       stage_content->setProperty("stage-layout-dirty", true);
                     });

  stage_scroll->setWidget(stage_content);
  stage_layout->addWidget(stage_scroll, 1);
  main_layout->addWidget(stage, 1);
  auto* bar = new QFrame(main);
  bar->setObjectName("ControlBar");
  auto* controls = new QHBoxLayout(bar);
  controls->setContentsMargins(24, 9, 24, 9);
  controls->setSpacing(12);
  auto* microphone =
      Control(bar, controls, theme::Icon::MicOff,
              QStringLiteral("麦克风不可用\n设备待确认"), "room-microphone");
  view.microphone = microphone;
  microphone->parentWidget()->setEnabled(false);
  microphone->parentWidget()->setToolTip(
      QStringLiteral("采集设备待确认，当前不采集或发送音频"));
  view.mute = Control(bar, controls, theme::Icon::Headphones,
                      QStringLiteral("收听"), "mute-playback");
  controls->addStretch();
  view.gain = new QSlider(Qt::Horizontal, bar);
  view.gain->setObjectName("gain");
  view.gain->setRange(0, 100);
  view.gain->setValue(25);
  view.gain->setMinimumWidth(90);
  view.gain->setAccessibleName(QStringLiteral("播放音量"));
  controls->addWidget(view.gain, 1);
  view.gain_value = Text(bar, "25%", "Value");
  view.gain_value->setMinimumWidth(42);
  controls->addWidget(view.gain_value);
  view.gain_state = Text(bar, QStringLiteral("不可用"), "Hint");
  controls->addWidget(view.gain_state);
  QObject::connect(view.gain, &QSlider::valueChanged, view.gain_value,
                   [view](int value) {
                     view.gain_value->setText(QStringLiteral("%1%").arg(value));
                   });
  view.apply_gain = theme::Button(QStringLiteral("应用音量"), "default", bar);
  view.apply_gain->setObjectName("apply-gain");
  controls->addWidget(view.apply_gain);
  auto* settings = Control(bar, controls, theme::Icon::Settings,
                           QStringLiteral("设备"), "room-settings");
  view.device_settings = settings;
  view.stop = Control(bar, controls, theme::Icon::Leave, QStringLiteral("离开"),
                      "leave");
  main_layout->addWidget(bar);

  auto* side = new QFrame(room);
  side->setObjectName("RoomSidebar");
  side->setFixedWidth(330);
  auto* side_layout = new QVBoxLayout(side);
  side_layout->setContentsMargins(14, 12, 14, 14);
  auto* tabs = new SegmentedControl(false, side);
  tabs->AddItem("members", QStringLiteral("成员"));
  tabs->AddItem("devices", QStringLiteral("设备"));
  tabs->AddItem("status", QStringLiteral("状态"));
  side_layout->addWidget(tabs);
  auto* side_pages = new QStackedWidget(side);
  side_layout->addWidget(side_pages, 1);
  auto* member_page = new QWidget(side_pages);
  auto* member_layout = new QVBoxLayout(member_page);
  member_layout->setContentsMargins(0, 0, 0, 0);
  view.member_policy =
      Text(member_page, QStringLiteral("发言状态待同步"), "Hint");
  view.member_policy->setStyleSheet(
      "background:#10171e;border:1px solid "
      "#22313e;border-radius:8px;padding:9px;");
  member_layout->addWidget(view.member_policy);
  view.members = new QListWidget(member_page);
  view.members->setObjectName("members");
  member_layout->addWidget(view.members, 1);
  side_pages->addWidget(member_page);
  auto* audio_page = new QWidget(side_pages);
  auto* audio_layout = new QVBoxLayout(audio_page);
  audio_layout->addWidget(
      Text(audio_page, QStringLiteral("播放设备"), "PanelHead"));
  view.output = Text(audio_page, {}, "Hint");
  view.audio = Text(audio_page, {}, "Hint");
  audio_layout->addWidget(view.output);
  audio_layout->addWidget(view.audio);
  view.sidebar_device_settings =
      theme::Button(QStringLiteral("设备设置"), "default", audio_page);
  view.sidebar_device_settings->setObjectName("sidebar-device-settings");
  audio_layout->addWidget(view.sidebar_device_settings);
  audio_layout->addWidget(
      Text(audio_page, QStringLiteral("麦克风输入"), "PanelHead"));
  auto* input = new QComboBox(audio_page);
  view.room_capture_device = input;
  input->setObjectName("room-microphone-device");
  input->addItem(QStringLiteral("采集设备待确认"));
  input->setEnabled(false);
  audio_layout->addWidget(input);
  view.room_capture_hint =
      Text(audio_page, QStringLiteral("未启用采集；未发送音频。"), "Hint");
  audio_layout->addWidget(view.room_capture_hint);
  audio_layout->addStretch();
  side_pages->addWidget(audio_page);
  auto* diagnostics = new QWidget(side_pages);
  view.diagnostics = diagnostics;
  auto* diagnostic_layout = new QVBoxLayout(diagnostics);
  diagnostic_layout->addWidget(
      Text(diagnostics, QStringLiteral("连接状态"), "PanelHead"));
  view.status = Text(diagnostics, {}, "status");
  view.statistics = Text(diagnostics, {}, "Hint");
  diagnostic_layout->addWidget(view.status);
  diagnostic_layout->addWidget(view.statistics);
  diagnostic_layout->addStretch();
  auto* diagnostic_scroll = new QScrollArea(side_pages);
  diagnostic_scroll->setWidgetResizable(true);
  diagnostic_scroll->setFrameShape(QFrame::NoFrame);
  diagnostic_scroll->setWidget(diagnostics);
  side_pages->addWidget(diagnostic_scroll);
  QObject::connect(tabs, &SegmentedControl::CurrentIdChanged, side_pages,
                   [side_pages](const QString& id) {
                     side_pages->setCurrentIndex(
                         id == "members" ? 0 : id == "devices" ? 1 : 2);
                   });
  QObject::connect(settings, &QAbstractButton::clicked, tabs,
                   [tabs, side_pages] {
                     tabs->SetCurrentId("devices");
                     side_pages->setCurrentIndex(1);
                   });
  room_layout->addWidget(side);
}
}  // namespace rtc_client::ui
