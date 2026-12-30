// Copyright (c) 2026 rtc-rk-win contributors.
/** @file device_settings.cpp
 *  @brief Shared draft controls; never enumerates devices or owns media.
 */
#include "device_settings.h"
#include <QAbstractButton>
#include <QComboBox>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>
#include <QVariant>
#include "capture_projection.h"
#include "desktop/theme.h"
namespace rtc_client::ui {
namespace {
QLabel* Text(QWidget* parent, const QString& text) {
  auto* label = new QLabel(text, parent);
  label->setWordWrap(true);
  label->setTextFormat(Qt::PlainText);
  return label;
}
}  // namespace
class DeviceSettings::Impl final {
 public:
  Impl(QWidget* owner, Workspace& view) : view_(view) {
    dialog_ = new QDialog(owner);
    dialog_->setObjectName("DeviceSettingsDialog");
    dialog_->setWindowTitle(QStringLiteral("设备设置"));
    dialog_->setWindowModality(Qt::WindowModal);
    dialog_->resize(680, 670);
    auto* outer = new QVBoxLayout(dialog_);
    auto* scroll = new QScrollArea(dialog_);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    outer->addWidget(scroll, 1);
    auto* surface = theme::Card(scroll, "SettingsSurface");
    scroll->setWidget(surface);
    auto* layout = new QVBoxLayout(surface);
    layout->setSpacing(12);
    auto* title = Text(surface, QStringLiteral("设备设置"));
    title->setObjectName("DialogTitle");
    layout->addWidget(title);
    current_ = Text(surface, {});
    current_->setObjectName("device-current");
    layout->addWidget(current_);
    layout->addWidget(Text(surface, QStringLiteral("当前会话音量")));
    runtime_ = new QSlider(Qt::Horizontal, surface);
    runtime_->setObjectName("device-runtime-gain");
    runtime_->setRange(0, 100);
    live_value_ = Text(surface, {});
    apply_ = theme::Button(QStringLiteral("应用当前音量"), "default", surface);
    apply_->setObjectName("device-apply-gain");
    layout->addWidget(runtime_);
    layout->addWidget(live_value_);
    layout->addWidget(apply_);
    layout->addWidget(Text(surface, QStringLiteral("下次入房使用的播放设备")));
    devices_ = new QComboBox(surface);
    devices_->setObjectName("device-saved-output");
    devices_->setSizeAdjustPolicy(
        QComboBox::AdjustToMinimumContentsLengthWithIcon);
    devices_->setMinimumContentsLength(18);
    layout->addWidget(devices_);
    refresh_ = theme::Button(QStringLiteral("刷新设备列表"), "ghost", surface);
    refresh_->setObjectName("device-refresh");
    layout->addWidget(refresh_);
    inventory_ = Text(surface, {});
    inventory_->setObjectName("device-inventory");
    layout->addWidget(inventory_);
    layout->addWidget(
        Text(surface, QStringLiteral("默认播放音量（保存后下次入房生效）")));
    saved_ = new QSlider(Qt::Horizontal, surface);
    saved_->setObjectName("device-default-gain");
    saved_->setRange(0, 100);
    saved_value_ = Text(surface, {});
    layout->addWidget(saved_);
    layout->addWidget(saved_value_);
    notice_ = Text(surface, {});
    notice_->setObjectName("device-notice");
    layout->addWidget(notice_);
    layout->addWidget(Text(surface, QStringLiteral("麦克风输入")));
    microphone_ = new QComboBox(surface);
    auto* microphone = microphone_;
    microphone->addItem(QStringLiteral("采集设备待确认 · 当前关闭"));
    microphone->setEnabled(false);
    layout->addWidget(microphone);
    capture_hint_ = Text(surface, QStringLiteral("采集未启动；上行待接入。"));
    capture_hint_->setObjectName("device-capture-status");
    layout->addWidget(capture_hint_);
    result_ = Text(surface, {});
    result_->setObjectName("device-save-result");
    layout->addWidget(result_);
    auto* actions = new QHBoxLayout;
    save_ = theme::Button(QStringLiteral("保存默认设置"), "primary", surface);
    save_->setObjectName("device-save");
    auto* close = theme::Button(QStringLiteral("关闭"), "ghost", surface);
    actions->addWidget(save_);
    actions->addStretch();
    actions->addWidget(close);
    outer->addLayout(actions);
    QObject::connect(close, &QPushButton::clicked, dialog_, &QDialog::hide);
    auto show = [this] {
      dialog_->show();
      dialog_->raise();
    };
    QObject::connect(view_.device_settings, &QAbstractButton::clicked, dialog_,
                     show);
    QObject::connect(view_.prejoin_device_settings, &QPushButton::clicked,
                     dialog_, show);
    QObject::connect(view_.sidebar_device_settings, &QPushButton::clicked,
                     dialog_, show);
    QObject::connect(refresh_, &QPushButton::clicked, dialog_,
                     [this] { view_.refresh_devices->click(); });
    QObject::connect(save_, &QPushButton::clicked, dialog_,
                     [this] { view_.save_preferences->click(); });
    QObject::connect(apply_, &QPushButton::clicked, dialog_,
                     [this] { view_.apply_gain->click(); });
    QObject::connect(runtime_, &QSlider::valueChanged, dialog_,
                     [this](int value) {
                       if (view_.gain->isEnabled())
                         view_.gain->setValue(value);
                     });
    QObject::connect(saved_, &QSlider::valueChanged, dialog_,
                     [this](int value) {
                       if (view_.saved_gain->isEnabled())
                         view_.saved_gain->setValue(value);
                     });
    QObject::connect(devices_, QOverload<int>::of(&QComboBox::activated),
                     dialog_, [this](int index) {
                       if (!view_.playback_devices->isEnabled() || index <= 0)
                         return;
                       const auto identity =
                           devices_->itemData(index).toString();
                       if (!identity.isEmpty() &&
                           view_.playback_devices->findData(identity) > 0)
                         view_.output_identity->setText(identity);
                     });
  }
  ~Impl() { delete dialog_; }
  void Refresh(const frontend::FrontendSnapshot& state, bool closing,
               bool dirty) {
    const bool active =
        state.phase == frontend::FrontendPhase::kAuthenticating ||
        state.phase == frontend::FrontendPhase::kSession ||
        state.phase == frontend::FrontendPhase::kRecovering;
    current_->setText(
        state.session.phase == client_gateway::RuntimePhase::kRunning &&
                state.audio.enabled && state.audio.playing &&
                !state.audio.resources_closed && !state.output_identity.empty()
            ? QStringLiteral("当前输出：%1\n已应用音量：%2%")
                  .arg(QString::fromStdString(state.output_identity))
                  .arg(state.output_gain * 100, 0, 'f', 0)
            : state.session.phase == client_gateway::RuntimePhase::kRunning
                  ? QStringLiteral("当前未播放，请查看设备状态")
                  : QStringLiteral("当前没有正在播放的会话"));
    const QSignalBlocker runtime_block(runtime_), saved_block(saved_),
        devices_block(devices_);
    runtime_->setValue(view_.gain->value());
    runtime_->setEnabled(!closing && view_.gain->isEnabled());
    apply_->setEnabled(!closing && view_.apply_gain->isEnabled());
    live_value_->setText(QStringLiteral("%1% · %2")
                             .arg(runtime_->value())
                             .arg(view_.gain_state->text()));
    saved_->setValue(view_.saved_gain->value());
    saved_->setEnabled(!closing && view_.saved_gain->isEnabled());
    saved_value_->setText(QStringLiteral("%1%").arg(saved_->value()));
    bool same = devices_->count() == view_.playback_devices->count();
    for (int i = 0; same && i < devices_->count(); ++i)
      same = devices_->itemText(i) == view_.playback_devices->itemText(i) &&
             devices_->itemData(i) == view_.playback_devices->itemData(i);
    if (!same) {
      devices_->clear();
      for (int i = 0; i < view_.playback_devices->count(); ++i) {
        devices_->addItem(view_.playback_devices->itemText(i),
                          view_.playback_devices->itemData(i));
        devices_->setItemData(
            i, view_.playback_devices->itemData(i, Qt::ToolTipRole),
            Qt::ToolTipRole);
      }
    }
    devices_->setCurrentIndex(view_.playback_devices->currentIndex());
    devices_->setEnabled(!closing && view_.playback_devices->isEnabled());
    refresh_->setEnabled(!closing && view_.refresh_devices->isEnabled());
    save_->setEnabled(!closing && dirty && view_.save_preferences->isEnabled());
    inventory_->setText(view_.devices_message->text());
    const bool missing =
        view_.playback_devices->property("inventory-valid").toBool() &&
        !view_.output_identity->text().isEmpty() &&
        view_.playback_devices->findData(view_.output_identity->text()) <= 0;
    notice_->setText(
        active
            ? QStringLiteral("会话期间只调整当前音量。请关闭设置并离房后修改默"
                             "认设备和音量。")
            : missing ? QStringLiteral("已保存设备不在当前列表中，不会自动替换"
                                       "。请选择可用设备后保存。")
                      : QStringLiteral("保存默认设置不会打开设备或自动入房。"));
    microphone_->setItemText(0, CaptureDeviceLabel(view_, state));
    capture_hint_->setText(CaptureSummary(state));
    result_->setText(view_.config_message->text());
  }

 private:
  QComboBox* microphone_;
  QLabel* capture_hint_;
  Workspace& view_;
  QDialog* dialog_;
  QLabel *current_, *live_value_, *saved_value_, *inventory_, *notice_,
      *result_;
  QSlider *runtime_, *saved_;
  QComboBox* devices_;
  QPushButton *apply_, *refresh_, *save_;
};
DeviceSettings::DeviceSettings(QWidget* owner, Workspace& view)
    : impl_(std::make_unique<Impl>(owner, view)) {}
DeviceSettings::~DeviceSettings() = default;
void DeviceSettings::Refresh(const frontend::FrontendSnapshot& state,
                             bool closing, bool dirty) {
  impl_->Refresh(state, closing, dirty);
}
}  // namespace rtc_client::ui
