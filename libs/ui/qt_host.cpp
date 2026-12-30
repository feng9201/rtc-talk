// Copyright (c) 2026 rtc-rk-win contributors.
/** @file qt_host.cpp
 *  @brief Widgets project typed frontend state; no network or media SDK calls.
 */
#include "rtc_client/ui/qt_host.h"
#include <QAbstractButton>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QCommandLineOption>
#include <QCommandLineParser>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPaintEvent>
#include <QPainter>
#include <QPushButton>
#include <QScreen>
#include <QSlider>
#include <QStackedWidget>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>
#include <cstdint>
#include <memory>
#include <utility>
#include "argument_encoding.h"
#include "capture_projection.h"
#include "connection_editor.h"
#include "desktop/control_button.h"
#include "desktop/segmented_control.h"
#include "device_settings.h"
#include "diagnostics_panel.h"
#include "room_presence.h"
#include "room_video_bridge.h"
#include "token_input.h"
#include "video_viewport.h"
#include "workspace.h"
#include "rtc_client/client_api.h"
#include "rtc_client/client_gateway/session_runtime.h"
#include "rtc_client/frontend/session_host.h"
#include "rtc_client/identity/development_identity.h"
#include "rtc_client/logging/logger.h"
#include "rtc_client/platform/termination.h"
#include "rtc_client/ui/keyboard_application.h"
#include "rtc_client/ui/window.h"

namespace rtc_client::ui {
namespace {
using frontend::FrontendPhase;
QString Phase(client_gateway::RuntimePhase phase) {
  switch (phase) {
    case client_gateway::RuntimePhase::kIdle:
      return QStringLiteral("空闲");
    case client_gateway::RuntimePhase::kConnecting:
      return QStringLiteral("连接中");
    case client_gateway::RuntimePhase::kJoining:
      return QStringLiteral("入房中");
    case client_gateway::RuntimePhase::kRunning:
      return QStringLiteral("已入房");
    case client_gateway::RuntimePhase::kStopping:
      return QStringLiteral("离房及回收中");
    case client_gateway::RuntimePhase::kStopped:
      return QStringLiteral("已退出房间");
    case client_gateway::RuntimePhase::kFailed:
      return QStringLiteral("会话失败");
  }
  return QStringLiteral("未知状态");
}
QString Metric(std::uint32_t available, std::uint32_t bit,
               const QString& value) {
  return available & bit ? value : QStringLiteral("不可用");
}
class ClientWindow final : public QWidget {
 public:
  ClientWindow(frontend::FrontendSession& session,
               platform::TerminationSource& termination,
               const QCommandLineParser& arguments)
      : session_(session),
        signals_(termination),
        plaintext_(arguments.isSet("allow-insecure-development")),
        audio_diagnostics_(arguments.isSet("audio-diagnostics")) {
    EnableVideoWindowAlpha(this);
    setWindowTitle(QStringLiteral("RK 对讲客户端"));
    setWindowFlag(Qt::FramelessWindowHint);
    setWindowState(Qt::WindowFullScreen);
    views_ = CreateWorkspace(this, arguments);
    configuration_ =
        std::make_unique<ConnectionEditor>(this, views_, plaintext_);
    devices_ = std::make_unique<DeviceSettings>(this, views_);
    diagnostics_ = std::make_unique<DiagnosticsPanel>(this, views_);
    connect(views_.quit, &QPushButton::clicked, this, [this] { close(); });
    connect(views_.retry, &QPushButton::clicked, this, [this] {
      rejected_ = !session_.RetryNow();
      Refresh();
    });
    connect(views_.start, &QPushButton::clicked, this, [this] {
      if (configuration_->busy() || configuration_->dirty()) {
        return;
      }
      validation_error_.clear();
      frontend::StartRequest request;
      request.config_file = views_.config->text().toStdString();
      request.uid = views_.uid->text().toStdString();
      request.room = views_.room->text().toStdString();
      request.display = views_.display->text().toStdString();
      request.development_auth = views_.development_auth->isChecked();
      request.allow_plaintext = plaintext_;
#if defined(RTC_GUI_H264_VIDEO)
      if (const auto* screen = QGuiApplication::primaryScreen()) {
        request.video_canvas =
            WaylandCanvas{screen->geometry().width(),
                          screen->geometry().height(), "/run/wayland-0"};
      }
#endif
      if (!request.development_auth) {
        request.manual_credential =
            ReadManualToken(views_.manual_token->text());
        if (!request.manual_credential) {
          rejected_ = true;
          validation_error_ = QStringLiteral(
              "Token 格式或有效期无效，请提供含 exp 的未过期 JWT");
          Refresh();
          return;
        }
      }

      if (views_.override_gain->isChecked()) {
        request.output_gain = views_.gain->value() / 100.0;
      }
      rejected_ = !session_.Start(std::move(request));
      if (!rejected_) {
        views_.manual_token->clear();
        views_.manual_token->setEchoMode(QLineEdit::Password);
        views_.show_token->setText(QStringLiteral("显示"));
      }
      Refresh();
    });
    connect(views_.stop, &QAbstractButton::clicked, this, [this] {
      if (QMessageBox::question(this, QStringLiteral("离开房间？"),
                                QStringLiteral("将停止收听并退出当前房间。"),
                                QMessageBox::Yes | QMessageBox::No,
                                QMessageBox::No) == QMessageBox::Yes) {
        video_bridge_.Suspend(views_, session_.snapshot().generation);
        session_.Stop();
      }
    });
    connect(views_.apply_gain, &QPushButton::clicked, this, [this] {
      rejected_ = !session_.SetOutputGain(views_.gain->value() / 100.0,
                                          last_gain_generation_);
      if (rejected_) {
        views_.gain->setValue(
            static_cast<int>(session_.snapshot().output_gain * 100.0 + 0.5));
      }
      Refresh();
    });
    connect(views_.mute, &QAbstractButton::clicked, this, [this] {
      if (!views_.apply_gain->isEnabled() && !views_.gain->isEnabled()) {
        return;
      }
      views_.gain->setValue(
          session_.snapshot().output_gain == 0 ? last_audible_gain_ : 0);
      views_.apply_gain->setEnabled(views_.gain->isEnabled());
      views_.apply_gain->click();
    });
    connect(views_.development_auth, &QCheckBox::toggled, this,
            [this] { Refresh(); });
    connect(&timer_, &QTimer::timeout, this, [this] {
      if (signals_.Poll() != platform::TerminationState::kNone) {
        closing_ = true;
        video_bridge_.Suspend(views_, session_.snapshot().generation);
        session_.Close();
      }
      Refresh();
      if (closing_ && session_.snapshot().closed && !configuration_->busy() &&
          !diagnostics_->busy()) {
        close();
      }
    });
    timer_.start(50);
    Refresh();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    // Paint an opaque shell first. VideoViewport clears only confirmed video
    // apertures afterwards, so unrelated UI never exposes the lower layer.
    QPainter painter(this);
    painter.fillRect(rect(), QColor("#0b0d10"));
  }
  void closeEvent(QCloseEvent* event) override {
    if (session_.snapshot().closed && !configuration_->busy() &&
        !diagnostics_->busy()) {
      event->accept();
      return;
    }
    closing_ = true;
    views_.manual_token->clear();
    video_bridge_.Suspend(views_, session_.snapshot().generation);
    session_.Close();
    event->ignore();
    Refresh();
  }

 private:
  RoomVideoBridge video_bridge_;
  unsigned media_log_ticks_ = 0;
  void Refresh() {
    configuration_->Poll();
    const auto state = session_.snapshot();
    views_.members_summary->setText(state.members.ready
                                        ? QStringLiteral("%1 人（含本机）")
                                              .arg(state.members.members.size())
                                        : QStringLiteral("等待成员同步"));
    if (!state.members.ready) {
      if (members_ready_) {
        UpdateRoomPresence(views_, state.members);
      }
      members_ready_ = false;
    } else if (!members_ready_ || members_revision_ != state.members.revision ||
               members_generation_ != state.generation) {
      UpdateRoomPresence(views_, state.members);
      members_ready_ = true;
      members_revision_ = state.members.revision;
      members_generation_ = state.generation;
      logging::Emit(logging::Level::kInfo, "frontend.members",
                    {{"generation", state.generation},
                     {"sequence", state.members.revision},
                     {"count", state.members.members.size()},
                     {"ok", true}});
    }
    const bool room_active =
        state.session.phase == client_gateway::RuntimePhase::kRunning ||
        state.session.phase == client_gateway::RuntimePhase::kStopping ||
        (state.recovery_attempt != 0 &&
         state.phase != FrontendPhase::kFinished);
    views_.pages->setCurrentIndex(room_active ? 1 : 0);
    video_bridge_.Refresh(views_, state, [this, &state](RenderScene scene) {
      return session_.SetVideoScene(std::move(scene), state.generation);
    });
    const bool log_media = ++media_log_ticks_ % 20 == 0;
    if (audio_diagnostics_ && state.audio.enabled && log_media) {
      logging::Emit(logging::Level::kInfo, "frontend.audio",
                    {{"generation", state.audio.generation},
                     {"count", state.audio.audio_tracks},
                     {"channels", state.audio.configured_channels},
                     {"playing", state.audio.playing != 0},
                     {"recording", state.audio.recording != 0},
                     {"code", state.audio.error}});
      const auto& stats = state.statistics;
      protocol::Json fields{{"generation", stats.generation},
                            {"sequence", stats.sample_id},
                            {"streams", stats.streams},
                            {"available", stats.available}};
      if (stats.available & RTC_CLIENT_AUDIO_PACKETS_AVAILABLE)
        fields["packets"] = stats.packets;
      if (stats.available & RTC_CLIENT_AUDIO_BYTES_AVAILABLE)
        fields["bytes"] = stats.bytes;
      if (stats.available & RTC_CLIENT_AUDIO_LOSS_AVAILABLE)
        fields["lost"] = stats.lost;
      if (stats.available & RTC_CLIENT_AUDIO_JITTER_AVAILABLE)
        fields["jitter_ms"] = stats.max_jitter_seconds * 1000.0;
      logging::Emit(logging::Level::kInfo, "frontend.audio-rtp", fields);
    }
    if (state.video.enabled && log_media) {
      logging::Emit(logging::Level::kInfo, "frontend.video-inbound",
                    {{"generation", state.video.generation},
                     {"count", state.video.inbound_streams},
                     {"sequence", state.video.all_packets},
                     {"bytes", state.video.all_bytes},
                     {"code", state.video.inbound_available},
                     {"pending", state.video.received_frames},
                     {"retry", state.video.pli_requests},
                     {"ok", state.video.report_received != 0}});
      logging::Emit(logging::Level::kInfo, "frontend.video-route",
                    {{"pc", state.video.mid},
                     {"reason", state.video.source == 2 ? "screen" : "camera"},
                     {"count", state.video.decoder_created},
                     {"pending", state.video.views[0].id},
                     {"ok", state.video.sink_bound != 0}});
      logging::Emit(logging::Level::kInfo, "frontend.video-scene",
                    {{"generation", state.video.generation},
                     {"sequence", state.video.requested_revision},
                     {"count", state.video.completed_revision},
                     {"pending", state.video.scene_revision},
                     {"code", state.video.scene_error},
                     {"ok", state.video.selected != 0}});
      logging::Emit(logging::Level::kInfo, "frontend.video-decoder",
                    {{"generation", state.video.generation},
                     {"count", state.video.decoder_inputs},
                     {"sequence", state.video.decoder_outputs},
                     {"pending", state.video.decoder_configured},
                     {"dropped", state.video.decoder_faults},
                     {"code", state.video.decoder_code},
                     {"native_code", state.video.decoder_native_code}});
      logging::Emit(logging::Level::kInfo, "frontend.video",
                    {{"generation", state.video.generation},
                     {"count", state.video.accepted_frames},
                     {"sequence", state.video.submitted_frames},
                     {"code", state.video.presenter_status},
                     {"dropped", state.video.unsupported_frames +
                                     state.video.rejected_frames},
                     {"ok", state.video.views[0].committed != 0}});
      logging::Emit(logging::Level::kInfo, "frontend.video-rtp",
                    {{"generation", state.video.generation},
                     {"count", state.video.packets},
                     {"bytes", state.video.bytes},
                     {"sequence", state.video.decoded_frames},
                     {"code", state.video.statistics_available}});
    }
    const bool busy = state.phase == FrontendPhase::kAuthenticating ||
                      state.phase == FrontendPhase::kSession ||
                      state.phase == FrontendPhase::kRecovering;
    views_.retry->setVisible(state.phase == FrontendPhase::kRecovering);
    views_.retry->setEnabled(!closing_);
    views_.start->setText(state.phase == FrontendPhase::kFinished &&
                                  (state.session.error || state.startup_error)
                              ? QStringLiteral("重新连接")
                              : QStringLiteral("进入房间"));
    if (auto* control =
            qobject_cast<ControlButton*>(views_.stop->parentWidget()))
      control->SetText(state.phase == FrontendPhase::kRecovering
                           ? QStringLiteral("取消重连")
                           : QStringLiteral("离开"));
    views_.stage_filter->SetEnabled(!closing_ &&
                                    state.session.phase ==
                                        client_gateway::RuntimePhase::kRunning);
    views_.stage_layout->SetEnabled(!closing_ &&
                                    state.session.phase ==
                                        client_gateway::RuntimePhase::kRunning);
    UpdateMediaMode(views_, state.media_mode);
    const auto& transition = state.media_transition;
    if (transition.phase != 0) {
      const auto target = transition.target == RTC_CLIENT_MODE_P2P
                              ? QStringLiteral("P2P")
                              : QStringLiteral("SFU");
      views_.media_mode->setText(
          transition.phase == 9
              ? QStringLiteral("媒体切换失败 · 正在恢复原路径")
              : QStringLiteral("正在切换至 %1").arg(target));
    } else if (transition.error) {
      views_.media_mode->setToolTip(
          QStringLiteral("上次切换未完成（错误 %1），当前模式以标签为准")
              .arg(transition.error));
    }
    views_.start->setEnabled(
        application::SupportedMediaPreference(
            static_cast<application::MediaPreference>(
                views_.media_preference->currentData().toInt())) &&
        !busy && !closing_ && !configuration_->busy() &&
        !configuration_->dirty() &&
        (views_.development_auth->isChecked() ||
         !views_.manual_token->text().isEmpty()));
    views_.development_auth->setEnabled(!busy && !closing_);
    views_.authentication->setEnabled(!busy && !closing_);
    views_.manual_token->setEnabled(!busy && !closing_);
    views_.show_token->setEnabled(!busy && !closing_);
    views_.stop->setEnabled(busy && !closing_);
    for (auto* field :
         {views_.config, views_.uid, views_.room, views_.display}) {
      field->setEnabled(!busy && !closing_);
    }
    configuration_->SetSessionActive(busy || closing_);
    views_.override_gain->setEnabled(!busy && !closing_);
    const bool can_gain =
        !closing_ &&
        state.session.phase == client_gateway::RuntimePhase::kRunning &&
        state.audio.enabled && !state.session.gain_pending;
    views_.gain->setEnabled(
        can_gain || (!busy && !closing_ && views_.override_gain->isChecked()));
    const int applied_gain = static_cast<int>(state.output_gain * 100.0 + 0.5);
    views_.apply_gain->setEnabled(can_gain &&
                                  views_.gain->value() != applied_gain);
    views_.mute->setEnabled(can_gain);
    if (auto* control =
            qobject_cast<ControlButton*>(views_.mute->parentWidget())) {
      control->SetText(!can_gain && !state.session.gain_pending
                           ? QStringLiteral("未播放")
                           : state.output_gain == 0 ? QStringLiteral("已静音")
                                                    : QStringLiteral("收听中"));
      control->SetIcon(state.output_gain == 0 ? theme::Icon::HeadphonesOff
                                              : theme::Icon::Headphones);
    }

    views_.mute->setToolTip(state.output_gain == 0
                                ? QStringLiteral("恢复收听")
                                : QStringLiteral("静音播放"));
    views_.gain_state->setText(
        state.session.gain_pending
            ? QStringLiteral("应用中")
            : !can_gain ? QStringLiteral("不可用")
                        : state.session.gain_error
                              ? QStringLiteral("应用失败")
                              : views_.gain->value() != applied_gain
                                    ? QStringLiteral("待应用")
                                    : QStringLiteral("已应用"));
    if (state.output_gain > 0) {
      last_audible_gain_ = applied_gain > 0 ? applied_gain : 1;
    }
    if (!state.output_identity.empty() &&
        (last_gain_ != state.output_gain ||
         last_gain_generation_ != state.generation)) {
      views_.gain->setValue(static_cast<int>(state.output_gain * 100.0 + 0.5));
      last_gain_ = state.output_gain;
      last_gain_generation_ = state.generation;
    }
    if (state.session.gain_error &&
        state.session.gain_error != last_gain_error_) {
      views_.gain->setValue(static_cast<int>(state.output_gain * 100.0 + 0.5));
    }
    last_gain_error_ = state.session.gain_error;
    QString phase = state.phase == FrontendPhase::kAuthenticating
                        ? QStringLiteral("身份验证中")
                        : Phase(state.session.phase);
    if (state.phase == FrontendPhase::kFinished && state.startup_error != 0) {
      switch (state.startup_error) {
        case 1:
          phase = QStringLiteral("配置无法使用，请检查文件和设备参数");
          break;
        case 2:
          phase = QStringLiteral("身份验证失败，请检查服务和房间权限");
          break;
        case 5:
          phase =
              QStringLiteral("此构建不支持 P2P，请选择自动或仅 SFU 并保存配置");
          break;
        case 3:
          phase = QStringLiteral("客户端初始化失败，请检查依赖及配置");
          break;
        default:
          phase = QStringLiteral("内部错误，请查看诊断日志");
          break;
      }
    }
    if (state.phase == FrontendPhase::kFinished && !state.startup_error) {
      if (state.session.error == RTC_CLIENT_ERROR_FORBIDDEN)
        phase = QStringLiteral("房间不可用或已失去入房权限，自动重连已停止");
      if (state.session.error == RTC_CLIENT_ERROR_UNAUTHORIZED)
        phase = QStringLiteral("登录已失效或账号在其他终端登录，请重新连接");
    }
    if (state.session.error == RTC_CLIENT_ERROR_MEDIA_MODE_CONFLICT) {
      phase = QStringLiteral("媒体模式与房间条件冲突，请离房后检查模式配置");
    }
    if (state.phase == FrontendPhase::kRecovering) {
      phase = QStringLiteral("连接中断 · 第 %1/5 次重连，%2 秒后重试")
                  .arg(state.recovery_attempt)
                  .arg((state.retry_in_ms + 999) / 1000);
    } else if (state.credential_required) {
      phase = QStringLiteral("凭证已过期，请重新输入 Token 后连接");
    } else if (state.recovery_exhausted) {
      phase = QStringLiteral("自动重连次数或恢复时限已用尽，请重新连接");
    }
    if (!busy && !validation_error_.isEmpty()) {
      phase = validation_error_;
    }
    if (closing_) {
      phase = QStringLiteral("正在关闭，等待资源释放");
    }
    views_.summary->setText(
        phase +
        (rejected_ ? QStringLiteral(" · 请求未受理，请检查输入") : QString()));
    views_.room_title->setText(
        state.session.phase == client_gateway::RuntimePhase::kRunning
            ? QStringLiteral("房间：%1").arg(views_.room->text())
            : state.phase == FrontendPhase::kRecovering
                  ? phase
                  : state.recovery_attempt != 0 && busy
                        ? QStringLiteral("正在恢复房间：%1")
                              .arg(views_.room->text())
                        : QStringLiteral("尚未入房"));
    views_.status->setText(
        QStringLiteral("%1\n启动错误：%2；会话错误：%3；清理错误：%4%5")
            .arg(phase)
            .arg(state.startup_error)
            .arg(state.session.error)
            .arg(state.session.cleanup_error)
            .arg(rejected_ ? QStringLiteral("；请求未受理，请检查输入")
                           : QString()));
    views_.audio->setText(
        QStringLiteral(
            "音频：连接 %1，播放 %2，声道 %3，资源已释放 %4，错误 %5")
            .arg(state.audio.connected)
            .arg(state.audio.playing)
            .arg(state.audio.configured_channels)
            .arg(state.audio.resources_closed)
            .arg(state.audio.error));
    views_.output->setText(
        state.output_identity.empty()
            ? QStringLiteral("输出设备：由配置指定，尚未启动")
            : QStringLiteral("输出设备：%1\n已应用数字音量：%2%")
                  .arg(QString::fromStdString(state.output_identity))
                  .arg(state.output_gain * 100.0, 0, 'f', 0));
    if (state.session.gain_pending) {
      views_.output->setText(views_.output->text() +
                             QStringLiteral("；正在应用"));
    } else if (state.session.gain_error) {
      views_.output->setText(
          views_.output->text() +
          QStringLiteral("；音量操作错误：%1").arg(state.session.gain_error));
    }
    const auto& stats = state.statistics;
    views_.statistics->setText(
        QStringLiteral("接收包：%1  字节：%2  丢包报告：%3  "
                       "最大抖动：%4\n统计代际 %5 / 样本 %6")
            .arg(Metric(stats.available, RTC_CLIENT_AUDIO_PACKETS_AVAILABLE,
                        QString::number(stats.packets)))
            .arg(Metric(stats.available, RTC_CLIENT_AUDIO_BYTES_AVAILABLE,
                        QString::number(stats.bytes)))
            .arg(Metric(stats.available, RTC_CLIENT_AUDIO_LOSS_AVAILABLE,
                        QString::number(stats.lost)))
            .arg(Metric(
                stats.available, RTC_CLIENT_AUDIO_JITTER_AVAILABLE,
                QString::number(stats.max_jitter_seconds * 1000.0, 'f', 1) +
                    " ms"))
            .arg(stats.generation)
            .arg(stats.sample_id));
    // Product state projection must not depend on optional diagnostic logging.
    // Run after the shared gain/configuration widgets have been synchronized.
    UpdateCapture(views_, state);
    devices_->Refresh(state, closing_, configuration_->dirty());
    diagnostics_->Refresh(state, closing_);
  }
  frontend::FrontendSession& session_;
  platform::TerminationSource& signals_;
  const bool plaintext_;
  const bool audio_diagnostics_;
  Workspace views_{};
  std::unique_ptr<ConnectionEditor> configuration_;
  std::unique_ptr<DeviceSettings> devices_;
  std::unique_ptr<DiagnosticsPanel> diagnostics_;
  bool members_ready_ = false;
  std::uint64_t members_revision_ = 0;
  std::uint64_t members_generation_ = 0;
  int last_audible_gain_ = 25;
  std::uint64_t last_gain_generation_ = 0;
  double last_gain_ = -1;
  std::uint32_t last_gain_error_ = 0;
  QTimer timer_;
  bool closing_ = false;
  bool rejected_ = false;
  QString validation_error_;
};
int Run(int argc, char** argv) {
  auto termination = platform::TerminationSource::Create();
  auto identity_provider = identity::DevelopmentIdentity::Create();
  if (!termination || !identity_provider) {
    return 6;
  }
  ConfigureUtf8Arguments();
  KeyboardApplication application(argc, argv);
  QCommandLineParser arguments;
  arguments.addHelpOption();
  arguments.addOption(QCommandLineOption(
      "audio-diagnostics", "Explicit audio diagnostic logging (default off)"));
  arguments.addOption(
      QCommandLineOption("config", "Configuration file", "file"));
  arguments.addOption(QCommandLineOption("uid", "Device user", "uid"));
  arguments.addOption(QCommandLineOption("room", "Room", "room"));
  arguments.addOption(
      QCommandLineOption("display", "Display name", "name", "RK"));
  arguments.addOption(
      QCommandLineOption("log", "Log file", "file", "logs/rtc-talk-ui.log"));
  arguments.addOption(
      QCommandLineOption("development-auth", "Explicit development identity"));
  arguments.addOption(QCommandLineOption(
      "join-on-start", "Connect and join using the supplied startup fields"));
  arguments.addOption(QCommandLineOption(
      "allow-insecure-development", "Explicit HTTP/WS development permission"));
  arguments.addOption(
      QCommandLineOption("keyboard-dictionary", "Pinyin dictionary", "file"));
  arguments.process(application);
  if (arguments.isSet("keyboard-dictionary")) {
    application.SetKeyboardDictionary(arguments.value("keyboard-dictionary"));
  }
  logging::Runtime log(arguments.value("log").toStdString());
  if (!log.healthy()) {
    return 6;
  }
  auto session = frontend::FrontendSession::Create(*identity_provider, true);
  if (!session) {
    return 6;
  }
  auto window = CreateClientWindow(*session, *termination, arguments);
  window->showFullScreen();
  if (arguments.isSet("join-on-start")) {
    frontend::StartRequest request;
    request.config_file = arguments.value("config").toStdString();
    request.uid = arguments.value("uid").toStdString();
    request.room = arguments.value("room").toStdString();
    request.display = arguments.value("display").toStdString();
    request.development_auth = arguments.isSet("development-auth");
    request.allow_plaintext = arguments.isSet("allow-insecure-development");
    if (!session->Start(std::move(request))) {
      return 2;
    }
  }
  const int result = application.exec();
  session->Close();
  const auto final_state = session->snapshot();
  window.reset();
  session.reset();
  if (result != 0) {
    return result;
  }
  return final_state.startup_error || final_state.session.error ||
                 final_state.session.cleanup_error
             ? 5
             : 0;
}
}  // namespace
std::unique_ptr<QWidget> CreateClientWindow(
    frontend::FrontendSession& session,
    platform::TerminationSource& termination,
    const QCommandLineParser& arguments) {
  return std::make_unique<ClientWindow>(session, termination, arguments);
}
int RunQtClient(int argc, char** argv) noexcept {
  try {
    return Run(argc, argv);
  } catch (...) {
    return 6;
  }
}
}  // namespace rtc_client::ui
