// Copyright (c) 2026 rtc-rk-win contributors.
/** @file prejoin_page.cpp
 *  @brief Windows-derived two-column prejoin page implementing HTML V1.1.
 */
#include "prejoin_page.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCommandLineParser>
#include <QDialog>
#include <QFormLayout>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QStackedWidget>
#include <QVBoxLayout>
#include "desktop/segmented_control.h"
#include "desktop/theme.h"
#include "rtc_client/application/media_mode.h"
namespace rtc_client::ui {
namespace {
QLabel* Label(QWidget* owner, const QString& text,
              const QString& name = "Hint") {
  auto* label = new QLabel(text, owner);
  label->setObjectName(name);
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText);
  return label;
}
QLineEdit* Input(QWidget* owner, const QString& text, const QString& name,
                 int limit) {
  auto* input = new QLineEdit(text, owner);
  input->setObjectName(name);
  input->setMaxLength(limit);
  return input;
}
void Field(QGridLayout* layout, int row, int column, const QString& title,
           QWidget* input, int span = 1) {
  auto* label = Label(input->parentWidget(), title, "FieldLabel");
  label->setBuddy(input);
  layout->addWidget(label, row * 2, column, 1, span);
  layout->addWidget(input, row * 2 + 1, column, 1, span);
}
}  // namespace
void BuildPrejoinPage(Workspace& view, QWidget* owner,
                      const QCommandLineParser& arguments) {
  auto* scroll = new QScrollArea(view.pages);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  auto* page = new QWidget(scroll);
  page->setObjectName("PrejoinContent");
  scroll->setWidget(page);
  view.pages->addWidget(scroll);
  auto* columns = new QHBoxLayout(page);
  columns->setContentsMargins(32, 28, 32, 28);
  columns->setSpacing(24);
  auto* card = theme::Card(page);
  auto* left = new QVBoxLayout(card);
  left->setContentsMargins(28, 28, 28, 28);
  left->setSpacing(16);
  left->addWidget(Label(card, QStringLiteral("连接与入房"), "Title"));
  left->addWidget(Label(
      card, QStringLiteral("选择房间与播放设备，开始对讲收听。"), "Subtitle"));
  auto* form = new QGridLayout;
  form->setHorizontalSpacing(18);
  form->setVerticalSpacing(10);
  form->setColumnStretch(0, 1);
  form->setColumnStretch(1, 1);
  view.endpoint = Input(card, {}, "endpoint", 2048);
  view.endpoint->setPlaceholderText("wss://server/talk/v1/ws");
  view.uid = Input(card, arguments.value("uid"), "uid", 64);
  view.display = Input(card, arguments.value("display"), "display", 64);
  view.room = Input(card, arguments.value("room"), "room", 64);
  Field(form, 0, 0, QStringLiteral("服务地址"), view.endpoint, 2);
  Field(form, 1, 0, QStringLiteral("设备用户"), view.uid);
  Field(form, 1, 1, QStringLiteral("显示名称"), view.display);
  Field(form, 2, 0, QStringLiteral("房间 ID"), view.room, 2);
  view.media_preference = new QComboBox(card);
  view.media_preference->setObjectName("media-preference");
  view.media_preference->addItem(
      application::P2pReceiveAvailable()
          ? QStringLiteral("自动（两人 P2P，多人 SFU）")
          : QStringLiteral("自动（此构建仅 SFU）"),
      0);
  view.media_preference->addItem(QStringLiteral("仅 SFU"), 1);
  view.media_preference->setToolTip(QStringLiteral(
      "自动跟随服务端选择 P2P/SFU；仅 SFU 始终使用 SFU。修改后请保存配置。"));
  Field(form, 3, 0, QStringLiteral("媒体模式偏好"), view.media_preference, 2);
  left->addLayout(form);
  auto* auth = theme::Card(card, "SubtleCard");
  auto* auth_layout = new QVBoxLayout(auth);
  auth_layout->setContentsMargins(16, 14, 16, 14);
  auth_layout->setSpacing(10);
  auth_layout->addWidget(Label(auth, QStringLiteral("身份认证"), "TitleSmall"));
  view.authentication = new QComboBox(auth);
  view.authentication->setObjectName("authentication");
  view.authentication->addItem(QStringLiteral("开发认证 /dev/token"));
  view.authentication->addItem(QStringLiteral("手动输入 Token"));
  view.authentication->hide();
  auto* auth_modes = new SegmentedControl(false, auth);
  auth_modes->AddItem("dev", QStringLiteral("开发认证 /dev/token"));
  auth_modes->AddItem("manual", QStringLiteral("手动输入 Token"));
  auth_layout->addWidget(auth_modes);
  for (auto* button : auth_modes->findChildren<QPushButton*>()) {
    button->setFocusPolicy(Qt::StrongFocus);
  }
  QObject::connect(auth_modes, &SegmentedControl::CurrentIdChanged,
                   view.authentication, [view](const QString& id) {
                     view.authentication->setCurrentIndex(id == "dev" ? 0 : 1);
                   });
  view.development_auth = new QCheckBox(auth);
  view.development_auth->setObjectName("development-auth");
  view.development_auth->setChecked(arguments.isSet("development-auth"));
  view.development_auth->hide();
  auto* token_row = new QWidget(auth);
  auto* token_layout = new QHBoxLayout(token_row);
  token_layout->setContentsMargins(0, 0, 0, 0);
  view.manual_token = Input(token_row, {}, "manual-token", 8192);
  view.manual_token->setProperty("Sensitive", true);
  view.manual_token->setEchoMode(QLineEdit::Password);
  view.manual_token->setPlaceholderText(QStringLiteral("输入已签发的 Token"));
  view.show_token = theme::Button(QStringLiteral("显示"), "ghost", token_row);
  view.show_token->setObjectName("show-token");
  token_layout->addWidget(view.manual_token, 1);
  token_layout->addWidget(view.show_token);
  auth_layout->addWidget(token_row);
  auto* auth_hint = Label(auth, {});
  auth_layout->addWidget(auth_hint);
  auto update_auth = [view, token_row, auth_hint, auth_modes](int mode) {
    auth_modes->SetCurrentId(mode == 0 ? "dev" : "manual");
    view.manual_token->clear();
    view.manual_token->setEchoMode(QLineEdit::Password);
    view.show_token->setText(QStringLiteral("显示"));
    view.development_auth->setChecked(mode == 0);
    token_row->setVisible(mode == 1);
    auth_hint->setText(
        mode == 0
            ? QStringLiteral("进入房间时获取凭证，不在本地保存 Token。")
            : QStringLiteral(
                  "仅用于本次连接，不随设置保存。服务端验证凭证与房间权限。"));
  };
  QObject::connect(view.authentication,
                   QOverload<int>::of(&QComboBox::currentIndexChanged), auth,
                   update_auth);
  view.authentication->setCurrentIndex(arguments.isSet("development-auth") ? 0
                                                                           : 1);
  update_auth(view.authentication->currentIndex());
  QObject::connect(
      view.show_token, &QPushButton::clicked, view.manual_token, [view] {
        const bool show = view.manual_token->echoMode() == QLineEdit::Password;
        view.manual_token->setEchoMode(show ? QLineEdit::Normal
                                            : QLineEdit::Password);
        view.show_token->setText(show ? QStringLiteral("隐藏")
                                      : QStringLiteral("显示"));
      });
  left->addWidget(auth);
  view.config_message = Label(card, {});
  view.config_message->setObjectName("config-message");
  left->addWidget(view.config_message);
  left->addStretch();
  auto* actions = new QHBoxLayout;
  auto* settings = theme::Button(QStringLiteral("连接设置"), "ghost", card);
  settings->setObjectName("connection-settings");
  view.start = theme::Button(QStringLiteral("进入房间"), "primary", card);
  view.start->setObjectName("join");
  actions->addWidget(settings);
  actions->addStretch();
  actions->addWidget(view.start);
  left->addLayout(actions);
  columns->addWidget(card, 60, Qt::AlignTop);
  auto* devices = theme::Card(page);
  auto* right = new QVBoxLayout(devices);
  right->setContentsMargins(28, 28, 28, 28);
  right->setSpacing(14);
  auto* device_header = new QHBoxLayout;
  device_header->addWidget(Label(devices, QStringLiteral("播放设备"), "Title"),
                           1);
  view.refresh_devices =
      theme::Button(QStringLiteral("刷新"), "ghost", devices);
  view.refresh_devices->setObjectName("refresh-devices");
  device_header->addWidget(view.refresh_devices);
  right->addLayout(device_header);
  right->addWidget(Label(devices, QStringLiteral("音频输出"), "FieldLabel"));
  view.playback_devices = new QComboBox(devices);
  view.playback_devices->setObjectName("playback-devices");
  view.playback_devices->setSizeAdjustPolicy(
      QComboBox::AdjustToMinimumContentsLengthWithIcon);
  view.playback_devices->setMinimumContentsLength(12);
  view.playback_devices->addItem(QStringLiteral("刷新后选择设备"));
  right->addWidget(view.playback_devices);
  view.devices_message =
      Label(devices, QStringLiteral("按完整标识保存，不依赖声卡排序。"));
  view.devices_message->setObjectName("devices-message");
  right->addWidget(view.devices_message);
  auto* volume_heading = new QHBoxLayout;
  volume_heading->addWidget(
      Label(devices, QStringLiteral("默认播放音量"), "FieldLabel"), 1);
  auto* volume_value = Label(devices, "25%", "Value");
  volume_value->setObjectName("saved-gain-value");
  volume_heading->addWidget(volume_value);
  right->addLayout(volume_heading);
  view.saved_gain = new QSlider(Qt::Horizontal, devices);
  view.saved_gain->setObjectName("saved-gain");
  view.saved_gain->setRange(0, 100);
  view.saved_gain->setValue(25);
  right->addWidget(view.saved_gain);
  QObject::connect(view.saved_gain, &QSlider::valueChanged, volume_value,
                   [volume_value](int value) {
                     volume_value->setText(QStringLiteral("%1%").arg(value));
                   });
  auto* scale = new QHBoxLayout;
  scale->addWidget(Label(devices, QStringLiteral("0% 静音")));
  scale->addStretch();
  scale->addWidget(Label(devices, QStringLiteral("100%")));
  right->addLayout(scale);
  auto* divider = new QFrame(devices);
  divider->setFrameShape(QFrame::HLine);
  right->addWidget(divider);
  right->addWidget(Label(devices, QStringLiteral("麦克风"), "TitleSmall"));
  auto* microphone = new QComboBox(devices);
  view.capture_device = microphone;
  microphone->setObjectName("microphone-device");
  microphone->addItem(QStringLiteral("采集设备待确认"));
  microphone->setEnabled(false);
  right->addWidget(microphone);
  view.capture_hint =
      Label(devices, QStringLiteral("未启用采集；上行音频待接入。"));
  right->addWidget(view.capture_hint);
  right->addStretch();
  auto* save = theme::Button(QStringLiteral("保存设置"), "default", devices);
  save->setObjectName("save-preferences");
  view.save_preferences = save;
  right->addWidget(save);
  view.prejoin_device_settings =
      theme::Button(QStringLiteral("设备设置"), "ghost", devices);
  view.prejoin_device_settings->setObjectName("prejoin-device-settings");
  right->addWidget(view.prejoin_device_settings);
  columns->addWidget(devices, 40, Qt::AlignTop);
  auto* dialog = new QDialog(owner);
  dialog->setObjectName("SettingsDialog");
  dialog->setWindowTitle(QStringLiteral("连接设置"));
  dialog->resize(640, 520);
  auto* details = new QVBoxLayout(dialog);
  details->setContentsMargins(24, 24, 24, 24);
  details->setSpacing(14);
  details->addWidget(Label(dialog, QStringLiteral("连接设置"), "Title"));
  auto* details_form = new QFormLayout;
  view.config = Input(dialog, arguments.value("config"), "config", 4096);
  view.ca_file = Input(dialog, {}, "ca-file", 4096);
  view.capture_identity = Input(dialog, {}, "capture-identity", 255);
  view.capture_identity->setPlaceholderText(
      QStringLiteral("留空不采集；hw:CARD=rockchipes83111,DEV=0"));
  view.capture_identity->setToolTip(
      QStringLiteral("仅启用本地采集，仍不发送音频。"));
  view.output_identity = Input(dialog, {}, "output-identity", 256);
  details_form->addRow(QStringLiteral("配置文件"), view.config);
  details_form->addRow(QStringLiteral("CA 证书文件"), view.ca_file);
  details_form->addRow(QStringLiteral("播放设备完整标识"),
                       view.output_identity);
  details_form->addRow(QStringLiteral("采集设备硬件标识（可选）"),
                       view.capture_identity);
  details->addLayout(details_form);
  view.receive_audio = new QCheckBox(QStringLiteral("接收远端音频"), dialog);
  view.receive_audio->setObjectName("receive-audio");
  details->addWidget(view.receive_audio);
  details->addWidget(Label(
      dialog,
      arguments.isSet("allow-insecure-development")
          ? QStringLiteral(
                "已明确允许本次开发连接使用 HTTP / WS；WSS 证书验证仍开启。")
          : QStringLiteral("默认只接受 WSS。开发明文连接须显式启动授权。")));
  auto* file_actions = new QGridLayout;
  view.new_config =
      theme::Button(QStringLiteral("新建配置"), "default", dialog);
  view.new_config->setObjectName("new-config");
  view.browse_config =
      theme::Button(QStringLiteral("选择文件…"), "default", dialog);
  view.browse_config->setObjectName("browse-config");
  view.load_config =
      theme::Button(QStringLiteral("读取配置"), "default", dialog);
  view.load_config->setObjectName("load-config");
  view.save_config =
      theme::Button(QStringLiteral("保存配置"), "primary", dialog);
  view.save_config->setObjectName("save-config");
  file_actions->addWidget(view.new_config, 0, 0);
  file_actions->addWidget(view.browse_config, 0, 1);
  file_actions->addWidget(view.load_config, 1, 0);
  file_actions->addWidget(view.save_config, 1, 1);
  details->addLayout(file_actions);
  details->addStretch();
  auto* done = theme::Button(QStringLiteral("关闭设置"), "ghost", dialog);
  details->addWidget(done);
  QObject::connect(done, &QPushButton::clicked, dialog, &QDialog::hide);
  QObject::connect(settings, &QPushButton::clicked, dialog, [dialog] {
    dialog->show();
    dialog->raise();
  });
  QObject::connect(save, &QPushButton::clicked, view.save_config,
                   &QPushButton::click);
  view.override_gain = new QCheckBox(owner);
  view.override_gain->hide();
}
}  // namespace rtc_client::ui
