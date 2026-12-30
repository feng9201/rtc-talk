// Copyright (c) 2026 rtc-rk-win contributors.
/** @file capture_projection.cpp
 *  @brief Display PCM capture and keep unavailable transmit action disabled.
 */
#include "capture_projection.h"
#include <QAbstractButton>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include "desktop/control_button.h"
namespace rtc_client::ui {
QString CaptureDeviceLabel(const Workspace& view,
                           const frontend::FrontendSnapshot& state) {
  if (state.capture.configured ||
      state.phase == frontend::FrontendPhase::kSession ||
      state.phase == frontend::FrontendPhase::kAuthenticating ||
      state.phase == frontend::FrontendPhase::kRecovering)
    return state.capture_identity.empty()
               ? QStringLiteral("未配置输入设备")
               : QString::fromStdString(state.capture_identity);
  return view.capture_identity && view.receive_audio &&
                 view.receive_audio->isChecked() &&
                 !view.capture_identity->text().isEmpty()
             ? view.capture_identity->text()
             : QStringLiteral("未配置输入设备");
}
QString CaptureSummary(const frontend::FrontendSnapshot& state) {
  const auto& c = state.capture;
  if (c.error) {
    const auto reason =
        c.error == 1
            ? QStringLiteral("参数无效")
            : c.error == 2
                  ? QStringLiteral("设备不可用")
                  : c.error == 3 ? QStringLiteral("格式不匹配")
                                 : c.error == 4 ? QStringLiteral("转换失败")
                                                : QStringLiteral("未知故障");
    return QStringLiteral("采集失败（%1，错误 %2）· 麦克风已关闭")
        .arg(reason)
        .arg(c.error);
  }
  if (!c.configured)
    return QStringLiteral("采集未启动；上行音频待接入。");
  return QStringLiteral(
             "%1 · 硬件 %2Hz / %3声道 / %4bit → %5Hz / %6声道 / %7bit\n"
             "采集块 %8 · 非零样本 %9；未发送音频。")
      .arg(c.recording ? QStringLiteral("正在本地采集")
                       : QStringLiteral("采集已停止"))
      .arg(c.hardware_rate)
      .arg(c.hardware_channels)
      .arg(c.hardware_bits)
      .arg(c.normalized_rate)
      .arg(c.normalized_channels)
      .arg(c.normalized_bits)
      .arg(c.counters_available ? QString::number(c.blocks)
                                : QStringLiteral("不可用"))
      .arg(c.counters_available ? QString::number(c.nonzero_samples)
                                : QStringLiteral("不可用"));
}
void UpdateCapture(Workspace& view, const frontend::FrontendSnapshot& state) {
  const auto device = CaptureDeviceLabel(view, state);
  for (auto* combo : {view.capture_device, view.room_capture_device}) {
    if (!combo)
      continue;
    if (combo->count() != 1 || combo->itemText(0) != device) {
      combo->clear();
      combo->addItem(device);
    }
    combo->setEnabled(
        false);  // Only the explicitly provisioned hardware profile.
  }
  const auto summary = CaptureSummary(state);
  for (auto* label : {view.capture_hint, view.room_capture_hint})
    if (label)
      label->setText(summary);
  if (view.microphone) {
    auto* control =
        qobject_cast<ControlButton*>(view.microphone->parentWidget());
    if (control) {
      control->SetText(state.capture.error
                           ? QStringLiteral("麦克风\n采集失败")
                           : QStringLiteral("麦克风\n上行待接入"));
      control->setEnabledState(false);
      control->setToolTip(summary);
    }
  }
}
}  // namespace rtc_client::ui
