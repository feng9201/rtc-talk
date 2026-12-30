// Copyright (c) 2026 rtc-rk-win contributors.
/** @file connection_editor.cpp
 *  @brief Explicit read/save, local draft and observable persistence failures.
 */
#include "connection_editor.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSlider>
#include <QWidget>
#include <chrono>
#include <exception>
#include "playback_selector.h"
namespace rtc_client::ui {
ConnectionEditor::ConnectionEditor(QWidget* owner, Workspace& view,
                                   bool allow_plaintext)
    : view_(view),
      playback_(std::make_unique<PlaybackSelector>(owner, view)),
      plaintext_(allow_plaintext) {
  QObject::connect(view_.load_config, &QPushButton::clicked, owner,
                   [this] { Submit(true); });
  QObject::connect(view_.save_config, &QPushButton::clicked, owner,
                   [this] { Submit(false); });
  QObject::connect(view_.new_config, &QPushButton::clicked, owner,
                   [this] { NewDraft(); });
  QObject::connect(view_.browse_config, &QPushButton::clicked, owner,
                   [this, owner] { Browse(owner); });
  QObject::connect(view_.config, &QLineEdit::textChanged, owner, [this] {
    loaded_file_.clear();
    dirty_ = creating_;
    view_.config_message->setText(
        creating_
            ? QStringLiteral("新建配置：请输入连接参数并保存到尚不存在的文件。")
            : QStringLiteral("路径已改变，请读取配置后编辑。"));
    Update();
  });
  auto changed = [this] {
    if (updating_) {
      return;
    }
    dirty_ = true;
    view_.config_message->setText(
        QStringLiteral("配置尚未保存；保存成功后才可入房。"));
  };
  for (auto* field : {view_.endpoint, view_.ca_file, view_.output_identity,
                      view_.capture_identity}) {
    QObject::connect(field, &QLineEdit::textChanged, owner, changed);
  }
  QObject::connect(view_.media_preference,
                   QOverload<int>::of(&QComboBox::currentIndexChanged), owner,
                   changed);
  QObject::connect(view_.receive_audio, &QCheckBox::toggled, owner, changed);
  QObject::connect(view_.receive_audio, &QCheckBox::toggled, owner,
                   [this] { Update(); });
  QObject::connect(view_.saved_gain, &QSlider::valueChanged, owner, changed);
  Update();
  if (!view_.config->text().isEmpty()) {
    startup_inventory_pending_ = true;
    Submit(true);
  }
}
void ConnectionEditor::Submit(bool load) {
  if (busy() || active_ || view_.config->text().isEmpty() ||
      (!load && !creating_ && loaded_file_ != view_.config->text())) {
    return;
  }
  const auto filename = view_.config->text().toStdString();
  frontend::ConnectionSettings settings;
  settings.endpoint = view_.endpoint->text().toStdString();
  settings.media_preference = static_cast<application::MediaPreference>(
      view_.media_preference->currentData().toInt());
  settings.ca_file = view_.ca_file->text().toStdString();
  settings.audio_receive = view_.receive_audio->isChecked();
  settings.output_identity = view_.output_identity->text().toStdString();
  settings.capture_identity = view_.capture_identity->text().toStdString();
  settings.gain = view_.saved_gain->value() == displayed_gain_
                      ? loaded_gain_
                      : view_.saved_gain->value() / 100.0;
  loading_ = load;
  const bool plaintext = plaintext_;
  const bool create = creating_;
  try {
    future_ = std::async(
        std::launch::async, [filename, settings, plaintext, load, create] {
          if (load) {
            return frontend::ReadConnectionSettings(filename, plaintext);
          }
          return create ? frontend::CreateConnectionSettings(filename, settings,
                                                             plaintext)
                        : frontend::WriteConnectionSettings(filename, settings,
                                                            plaintext);
        });
    view_.config_message->setText(load ? QStringLiteral("正在读取配置…")
                                       : QStringLiteral("正在保存配置…"));
  } catch (const std::exception&) {
    view_.config_message->setText(QStringLiteral("无法启动配置任务，未保存。"));
  }
  Update();
}
ConnectionEditor::~ConnectionEditor() = default;
bool ConnectionEditor::busy() const {
  return future_.valid() || playback_->busy();
}
void ConnectionEditor::Poll() {
  playback_->Poll();
  if (!future_.valid() || future_.wait_for(std::chrono::milliseconds(0)) !=
                              std::future_status::ready) {
    return;
  }
  frontend::ConfigurationResult result;
  try {
    result = future_.get();
  } catch (const std::exception&) {
    result.error = frontend::ConfigurationError::kRead;
  }
  if (result.error == frontend::ConfigurationError::kNone) {
    updating_ = true;
    view_.endpoint->setText(QString::fromStdString(result.settings.endpoint));
    view_.media_preference->setCurrentIndex(view_.media_preference->findData(
        static_cast<int>(result.settings.media_preference)));
    view_.ca_file->setText(QString::fromStdString(result.settings.ca_file));
    view_.output_identity->setText(
        QString::fromStdString(result.settings.output_identity));
    view_.capture_identity->setText(
        QString::fromStdString(result.settings.capture_identity));
    view_.receive_audio->setChecked(result.settings.audio_receive);
    view_.saved_gain->setValue(
        static_cast<int>(result.settings.gain * 100 + 0.5));
    loaded_gain_ = result.settings.gain;
    displayed_gain_ = view_.saved_gain->value();
    updating_ = false;
    loaded_file_ = view_.config->text();
    dirty_ = false;
    creating_ = false;
    view_.config_message->setText(
        loading_ ? QStringLiteral("配置已读取；读取不会连接服务器。")
                 : QStringLiteral("配置已保存；下次入房使用此文件。"));
  } else {
    switch (result.error) {
      case frontend::ConfigurationError::kExists:
        dirty_ = true;
        view_.config_message->setText(QStringLiteral(
            "文件已存在，未覆盖。请选择新路径，或读取已有文件后编辑。"));
        break;
      case frontend::ConfigurationError::kWrite:
        loaded_file_.clear();
        creating_ = false;
        dirty_ = true;
        view_.config_message->setText(
            QStringLiteral("保存失败，持久化状态可能不确定；请重新读取确认。"));
        break;
      case frontend::ConfigurationError::kInvalid:
        view_.config_message->setText(QStringLiteral(
            "配置无效，请检查地址、证书路径及播放参数；原文件未更改。"));
        break;
      default:
        loaded_file_.clear();
        view_.config_message->setText(QStringLiteral(
            "无法读取有效配置，请检查路径、权限、格式及开发连接策略。"));
        break;
    }
  }
  Update();
  if (startup_inventory_pending_) {
    startup_inventory_pending_ = false;
    if (result.error == frontend::ConfigurationError::kNone && !active_) {
      view_.refresh_devices->click();
    }
  }
}
void ConnectionEditor::NewDraft() {
  if (busy() || active_) {
    return;
  }
  creating_ = true;
  updating_ = true;
  loaded_file_.clear();
  loaded_gain_ = 0.25;
  displayed_gain_ = 25;
  view_.endpoint->clear();
  view_.media_preference->setCurrentIndex(0);
  view_.ca_file->clear();
  view_.receive_audio->setChecked(true);
  view_.output_identity->clear();
  view_.capture_identity->clear();
  view_.saved_gain->setValue(25);
  view_.config->clear();
  updating_ = false;
  dirty_ = true;
  view_.config_message->setText(
      QStringLiteral("新建配置：选择新文件路径，填写服务地址和已确认的播放设备"
                     "标识。默认音量 25%，麦克风关闭。"));
  Update();
}
void ConnectionEditor::Browse(QWidget* owner) {
  if (busy() || active_) {
    return;
  }
  const auto initial =
      view_.config->text().isEmpty() ? QDir::homePath() : view_.config->text();
  const auto options = QFileDialog::DontUseNativeDialog;
  const auto filename =
      creating_
          ? QFileDialog::getSaveFileName(
                owner, QStringLiteral("选择新配置位置（不会覆盖现有文件）"),
                initial, QStringLiteral("配置文件 (*.json)"), nullptr,
                options | QFileDialog::DontConfirmOverwrite)
          : QFileDialog::getOpenFileName(
                owner, QStringLiteral("选择配置文件"), initial,
                QStringLiteral("配置文件 (*.json)"), nullptr, options);
  if (filename.isEmpty()) {
    return;
  }
  view_.config->setText(filename);
  if (!creating_) {
    Submit(true);
  }
}
void ConnectionEditor::SetSessionActive(bool active) {
  active_ = active;
  Update();
}
void ConnectionEditor::Update() {
  const bool enabled = !active_ && !busy();
  view_.config->setEnabled(enabled);
  view_.load_config->setEnabled(enabled && !view_.config->text().isEmpty());
  view_.new_config->setEnabled(enabled);
  view_.browse_config->setEnabled(enabled);
  const bool editable =
      enabled && (creating_ || (!loaded_file_.isEmpty() &&
                                loaded_file_ == view_.config->text()));
  view_.save_config->setEnabled(editable && !view_.config->text().isEmpty());
  view_.save_preferences->setEnabled(view_.save_config->isEnabled());
  view_.save_config->setText(creating_ ? QStringLiteral("创建配置文件")
                                       : QStringLiteral("保存配置"));
  for (auto* field : {view_.endpoint, view_.ca_file}) {
    field->setEnabled(editable);
  }
  view_.media_preference->setEnabled(editable);
  view_.receive_audio->setEnabled(editable);
  playback_->SetEnabled(!active_ && !future_.valid(),
                        editable && view_.receive_audio->isChecked());
  view_.output_identity->setEnabled(editable &&
                                    view_.receive_audio->isChecked());
  view_.capture_identity->setEnabled(editable &&
                                     view_.receive_audio->isChecked());
  view_.saved_gain->setEnabled(editable && view_.receive_audio->isChecked());
}
}  // namespace rtc_client::ui
