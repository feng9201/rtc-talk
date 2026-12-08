// Copyright (c) 2026 rtc-rk-win contributors.
/** @file playback_selector.cpp
 *  @brief Nonblocking inventory; no automatic device substitution or media IO.
 */
#include "playback_selector.h"
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVariant>
#include <QWidget>
#include <chrono>
#include <exception>
#include <utility>
namespace rtc_client::ui {
PlaybackSelector::PlaybackSelector(QWidget* owner, Workspace& view,
                                   InventoryProvider provider)
    : view_(view), provider_(std::move(provider)) {
  QObject::connect(view_.refresh_devices, &QPushButton::clicked, owner,
                   [this] { Refresh(); });
  QObject::connect(view_.output_identity, &QLineEdit::textChanged, owner,
                   [this] { Synchronize(); });
  QObject::connect(view_.playback_devices,
                   QOverload<int>::of(&QComboBox::activated), owner,
                   [this](int index) {
                     if (!select_enabled_ || busy() || index <= 0) {
                       return;
                     }
                     const auto identity =
                         view_.playback_devices->itemData(index).toString();
                     if (!identity.isEmpty()) {
                       view_.output_identity->setText(identity);
                     }
                   });
  SetEnabled(false, false);
}
void PlaybackSelector::Refresh() {
  if (!refresh_enabled_ || busy()) {
    return;
  }
  try {
    future_ = std::async(std::launch::async, provider_);
    view_.devices_message->setText(QStringLiteral("正在枚举播放设备…"));
  } catch (const std::exception&) {
    view_.devices_message->setText(
        QStringLiteral("暂时无法刷新设备列表，请稍后重试。"));
  }
  SetEnabled(refresh_enabled_, select_enabled_);
}
void PlaybackSelector::Poll() {
  if (!busy() || future_.wait_for(std::chrono::milliseconds(0)) !=
                     std::future_status::ready) {
    return;
  }
  frontend::PlaybackInventory inventory;
  try {
    inventory = future_.get();
  } catch (const std::exception&) {
    inventory.error = frontend::PlaybackInventoryError::kBackend;
  }
  const QSignalBlocker blocker(view_.playback_devices);
  view_.playback_devices->setProperty(
      "inventory-valid",
      inventory.error == frontend::PlaybackInventoryError::kNone);
  view_.playback_devices->clear();
  view_.playback_devices->addItem(
      QStringLiteral("请选择设备；保留当前配置直到明确选择"));
  if (inventory.error != frontend::PlaybackInventoryError::kNone) {
    view_.devices_message->setText(
        inventory.error == frontend::PlaybackInventoryError::kUnsupported
            ? QStringLiteral(
                  "当前无法列出播放设备，请检查客户端安装；已保存设备未更改。")
            : QStringLiteral(
                  "设备列表刷新失败；已保存设备未更改，请检查设备及日志。"));
  } else {
    QMap<QString, int> counts;
    for (const auto& device : inventory.devices) {
      ++counts[QString::fromStdString(device.identity)];
    }
    unsigned excluded = inventory.unavailable_entries;
    for (const auto& device : inventory.devices) {
      const auto identity = QString::fromStdString(device.identity);
      if (identity.toStdString() != device.identity || identity.isEmpty() ||
          identity == "default" || counts.value(identity) != 1) {
        ++excluded;
        continue;
      }
      const auto name = QString::fromStdString(device.name);
      auto label = name.isEmpty() || name == identity
                       ? identity
                       : name + " [" + identity + "]";
      if (name == identity && name.contains(',')) {
        label = name.section(',', 0, 0);
      }
      view_.playback_devices->addItem(label, identity);
      view_.playback_devices->setItemData(view_.playback_devices->count() - 1,
                                          identity, Qt::ToolTipRole);
    }
    view_.devices_message->setText(
        QStringLiteral("找到 %1 个可用播放设备；另有 %2 项无法使用。")
            .arg(view_.playback_devices->count() - 1)
            .arg(excluded));
  }
  Synchronize();
  SetEnabled(refresh_enabled_, select_enabled_);
}
void PlaybackSelector::Synchronize() {
  const QSignalBlocker blocker(view_.playback_devices);
  const auto identity = view_.output_identity->text();
  const int index =
      identity.isEmpty() ? -1 : view_.playback_devices->findData(identity);
  view_.playback_devices->setCurrentIndex(index > 0 ? index : 0);
  view_.playback_devices->setToolTip(
      index > 0 ? identity
                : QStringLiteral("当前配置标识未在列表中确认；不会自动替换。"));
}
void PlaybackSelector::SetEnabled(bool refresh, bool select) {
  refresh_enabled_ = refresh;
  select_enabled_ = select;
  view_.refresh_devices->setEnabled(refresh && !busy());
  view_.playback_devices->setEnabled(select && !busy() &&
                                     view_.playback_devices->count() > 1);
}
}  // namespace rtc_client::ui
