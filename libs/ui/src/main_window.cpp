#include "rtcwin/ui/main_window.h"

#include "rtcwin/application/app_controller.h"
#include "rtcwin/application/diagnostics_exporter.h"
#include "rtcwin/client_gateway/c_abi_engine_client.h"
#include "rtcwin/ui/pages/prejoin_page.h"
#include "rtcwin/ui/pages/room_policy_dialog.h"
#include "rtcwin/ui/pages/room_page.h"
#include "rtcwin/ui/widgets/window_controls.h"
#include "widgets/msg_box/BubbleMsg.h"

#include <QResizeEvent>
#include <QDir>
#include <QStandardPaths>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <utility>

namespace rtcwin::ui {
namespace {

domain::PeerState MakePeer(const std::string& uid, const std::string& name,
                           domain::RoomRole role, bool muted, bool camera,
                           double level) {
  domain::PeerState peer;
  peer.uid = uid;
  peer.display_name = name;
  peer.role = role;
  peer.audio_muted = muted;
  peer.camera_on = camera;
  peer.audio_level = level;
  return peer;
}

domain::SessionSnapshot PreviewState() {
  domain::SessionSnapshot state;
  state.connection = domain::ConnectionPhase::Ready;
  state.join = domain::JoinPhase::Joined;
  state.room_id = "preview-room-204";
  state.self_uid = "self";
  state.self_display_name = "我";
  state.self_role = domain::RoomRole::Host;
  state.selected_uid = "u2";
  state.media_mode = "sfu";
  state.media_enabled = true;
  state.mic_muted = false;
  state.camera_on = true;
  state.talk_mode = domain::TalkMode::Free;
  state.policy.talk_mode = domain::TalkMode::Free;
  state.peers.push_back(MakePeer("u1", "陈工", domain::RoomRole::Member,
                                 false, true, 0.62));
  state.peers.push_back(MakePeer("u2", "李工", domain::RoomRole::Member,
                                 true, true, 0.35));
  state.peers.push_back(MakePeer("u3", "王工", domain::RoomRole::Member,
                                 false, false, 0.18));
  state.peers.push_back(MakePeer("u4", "赵工", domain::RoomRole::Member,
                                 true, false, 0.10));
  state.peers.push_back(MakePeer("u5", "运维值班", domain::RoomRole::Member,
                                 false, true, 0.45));
  return state;
}

QString DefaultLogPath() {
  const QByteArray override =
      qgetenv("RTCWIN_LOG_PATH").trimmed();
  if (!override.isEmpty()) return QString::fromUtf8(override);
  const QByteArray local = qgetenv("LOCALAPPDATA").trimmed();
  if (!local.isEmpty()) {
    return QString::fromUtf8(local) +
           QStringLiteral("/rtc-talk-win/logs/rtcwin.log");
  }
  return QStandardPaths::writableLocation(
             QStandardPaths::AppLocalDataLocation) +
         QStringLiteral("/rtc-talk-win/logs/rtcwin.log");
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : FramelessWindow(parent) {
  setObjectName(QStringLiteral("AppWindow"));
  setWindowTitle(QStringLiteral("RTC Talk"));
  BuildUi();
  ConnectSignals();
  QString settings_error;
  prejoin_page_->SetOptions(controller_->settings().Load(&settings_error));
  if (!settings_error.isEmpty()) {
    prejoin_page_->SetStatus(
        QStringLiteral("读取 Windows Credential Manager 失败：%1")
            .arg(settings_error),
        QStringLiteral("warn"));
  }
  controller_->RefreshCameras();
  controller_->RefreshAudioDevices();
  controller_->RefreshDesktopSources();
  ShowPrejoinPage();
}

MainWindow::~MainWindow() = default;

void MainWindow::BuildUi() {
  auto* layout = new QVBoxLayout(this);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);

  stack_ = new QStackedWidget(this);
  stack_->setObjectName(QStringLiteral("PageStack"));
  prejoin_page_ = new PrejoinPage(stack_);
  room_page_ = new RoomPage(stack_);
  controller_ = std::make_unique<application::AppController>(
      std::make_unique<client_gateway::CAbiEngineClient>());
  stack_->addWidget(prejoin_page_);
  stack_->addWidget(room_page_);
  layout->addWidget(stack_);

  window_controls_ = new WindowControls(this);
  window_controls_->raise();
  PositionWindowControls();
  join_error_bubble_ = new BubbleMsgWithClose(this);
  join_error_bubble_->setObjectName(QStringLiteral("JoinErrorBubble"));
  join_error_bubble_->hide();
}

void MainWindow::ConnectSignals() {
  connect(window_controls_, &WindowControls::MinimizeRequested, this,
          &QWidget::showMinimized);
  connect(window_controls_, &WindowControls::MaximizeRequested, this,
          &MainWindow::ToggleMaximize);
  connect(window_controls_, &WindowControls::CloseRequested, this,
          &QWidget::close);

  connect(prejoin_page_, &PrejoinPage::JoinRequested, this,
          &MainWindow::BeginJoin);
  connect(prejoin_page_, &PrejoinPage::SaveRequested, this,
          [this](const domain::PrejoinOptions& options) {
            QString error;
            if (controller_->settings().Save(options, &error)) {
              prejoin_page_->SetStatus(QStringLiteral("设置已保存"),
                                       QStringLiteral("ok"));
            } else {
              prejoin_page_->SetStatus(
                  QStringLiteral("设置保存失败：%1").arg(error),
                  QStringLiteral("danger"));
            }
          });
  connect(prejoin_page_, &PrejoinPage::PreviewToggleRequested, this,
          [this](bool start) {
            if (start) {
              StartSelectedCameraPreview();
            } else {
              UpdateStatus(QStringLiteral("正在关闭本地预览…"),
                           QStringLiteral("info"));
              controller_->StopCameraPreview();
            }
          });
  connect(prejoin_page_, &PrejoinPage::CameraRefreshRequested, controller_.get(),
          &application::AppController::RefreshCameras);
  connect(prejoin_page_, &PrejoinPage::CameraSelectionChanged, this,
          [this](int device_index) {
            if (!prejoin_page_->PreviewActive() || device_index < 0) return;
            prejoin_page_->SetPreviewPending(
                QStringLiteral("正在切换摄像头…"));
            const auto options = prejoin_page_->Options();
            controller_->StartCameraPreview(device_index, options.camera_width, options.camera_height);
          });

  connect(room_page_, &RoomPage::ScreenResolutionSelected, controller_.get(),
          &application::AppController::SetScreenResolution);
  connect(room_page_, &RoomPage::SettingsRequested, this, [this] {
    RoomPolicyDialog dialog(controller_->snapshot().policy, this);
    connect(&dialog, &RoomPolicyDialog::PolicyChanged, controller_.get(),
            &application::AppController::UpdateRoomPolicy);
    dialog.exec();
  });
  connect(room_page_, &RoomPage::LeaveRequested, controller_.get(),
          &application::AppController::LeaveRoom);
  connect(room_page_, &RoomPage::MicToggleRequested, controller_.get(),
          &application::AppController::ToggleMic);
  connect(room_page_, &RoomPage::MicFloorPressed, controller_.get(),
          &application::AppController::RequestFloor);
  connect(room_page_, &RoomPage::MicFloorReleased, controller_.get(),
          &application::AppController::ReleaseFloor);
  connect(room_page_, &RoomPage::MicFloorToggleRequested, controller_.get(),
          &application::AppController::ToggleFloor);
  connect(room_page_, &RoomPage::CameraToggleRequested, controller_.get(),
          &application::AppController::ToggleCamera);
  connect(room_page_, &RoomPage::ShareToggleRequested, controller_.get(),
          &application::AppController::ToggleShare);
  connect(room_page_, &RoomPage::DeafenToggleRequested, controller_.get(),
          &application::AppController::ToggleDeafened);
  connect(room_page_, &RoomPage::GrantFloorRequested, this,
          [this](const QString& uid, bool allow) {
            controller_->GrantFloor(uid.toStdString(), allow);
          });
  connect(room_page_, &RoomPage::KickMemberRequested, this,
          [this](const QString& uid) {
            controller_->KickMember(uid.toStdString());
          });
  connect(room_page_, &RoomPage::MuteAllRequested, this,
          [this] { controller_->MuteAll(); });
  connect(room_page_, &RoomPage::RefreshDeviceInventoryRequested, this,
          [this] {
            controller_->RefreshCameras();
            controller_->RefreshAudioDevices();
            controller_->RefreshDesktopSources();
          });
  connect(room_page_, &RoomPage::RecordingDeviceSelected, this,
          [this](const QString& id) {
            controller_->SelectRecordingDevice(id.toStdString());
          });
  connect(room_page_, &RoomPage::PlayoutDeviceSelected, this,
          [this](const QString& id) {
            controller_->SelectPlayoutDevice(id.toStdString());
          });
  connect(room_page_, &RoomPage::SystemAudioDeviceSelected, this,
          [this](const QString& id) {
            controller_->SelectSystemAudioDevice(id.toStdString());
          });
  connect(room_page_, &RoomPage::CameraSelected, controller_.get(),
          &application::AppController::SelectCamera);
  connect(room_page_, &RoomPage::DesktopSourceSelected, this,
          [this](const QString& id, bool window) {
            controller_->SelectScreenSource(id.toStdString(), window);
          });
  connect(room_page_, &RoomPage::DiagnosticsExportRequested, this,
          &MainWindow::ExportDiagnostics);
  connect(room_page_, &RoomPage::MemberSelected, this,
          [this](const QString& uid) {
            controller_->SelectPeer(uid.toStdString());
          });

  connect(controller_.get(), &application::AppController::SnapshotChanged,
          room_page_, &RoomPage::SetState);
  connect(controller_.get(),
          &application::AppController::CameraDevicesChanged, prejoin_page_,
          &PrejoinPage::SetCameraDevices);
  connect(controller_.get(),
          &application::AppController::AudioDevicesChanged, prejoin_page_,
          &PrejoinPage::SetAudioDevices);
  connect(controller_.get(),
          &application::AppController::AudioDevicesChanged, room_page_,
          &RoomPage::SetAudioDevices);
  connect(controller_.get(),
          &application::AppController::CameraDevicesChanged, room_page_,
          &RoomPage::SetCameraDevices);
  connect(controller_.get(),
          &application::AppController::DesktopSourcesChanged, room_page_,
          &RoomPage::SetDesktopSources);
  connect(controller_.get(),
          &application::AppController::CameraPreviewChanged, prejoin_page_,
          &PrejoinPage::SetPreviewActive);
  connect(controller_.get(),
          &application::AppController::LocalFrameReceived, prejoin_page_,
          &PrejoinPage::SetPreviewFrame);
  connect(controller_.get(),
          &application::AppController::LocalFrameReceived, room_page_,
          &RoomPage::SetVideoFrame);
  connect(controller_.get(),
          &application::AppController::RemoteFrameReceived, room_page_,
          &RoomPage::SetVideoFrame);
  connect(controller_.get(),
          &application::AppController::CameraPreviewChanged, this,
          [this](bool active, const QString& device, int width, int height,
                 int fps) {
            if (!active) return;
            UpdateStatus(
                QStringLiteral("muxPlayer 本地预览：%1 · %2×%3 @ %4 fps")
                    .arg(device)
                    .arg(width)
                    .arg(height)
                    .arg(fps),
                QStringLiteral("ok"));
          });
  connect(controller_.get(),
          &application::AppController::CameraDevicesChanged, this,
          [this](const QVector<domain::CameraDevice>& devices) {
            if (devices.isEmpty()) {
              UpdateStatus(QStringLiteral("未发现可用摄像头"),
                           QStringLiteral("warn"));
              return;
            }
            if (auto_preview_) {
              auto_preview_ = false;
              StartSelectedCameraPreview();
            }
          });
  connect(controller_.get(), &application::AppController::Joined, this,
          [this] {
            join_attempt_active_ = false;
            prejoin_page_->SetPreviewActive(false, {}, 0, 0, 0);
            ShowRoomPage();
          });
  connect(controller_.get(), &application::AppController::Left, this,
          [this] {
            join_attempt_active_ = false;
            ShowPrejoinPage();
            prejoin_page_->SetStatus(QStringLiteral("已离开房间"),
                                     QStringLiteral("info"));
          });
  connect(controller_.get(),
          &application::AppController::BusyChanged, this,
          [this](bool busy, const QString& message) {
            prejoin_page_->SetBusy(busy);
            room_page_->SetBusy(busy);
            if (!message.isEmpty()) {
              UpdateStatus(message, busy ? QStringLiteral("info")
                                         : QStringLiteral("default"));
            }
          });
  connect(controller_.get(), &application::AppController::ErrorOccurred,
          this, [this](const QString& message, const QString& detail) {
            const QString error_text = detail.isEmpty() ? message
                : QStringLiteral("%1：%2").arg(message, detail);
            if (join_attempt_active_ || stack_->currentWidget() == prejoin_page_) {
              join_attempt_active_ = false;
              // Validation errors arrive synchronously, without BusyChanged.
              prejoin_page_->SetBusy(false);
              join_error_bubble_->showMessage(BubbleType::Error, error_text);
            }
            if (prejoin_page_->PreviewPending()) {
              prejoin_page_->SetPreviewActive(false, {}, 0, 0, 0);
            }
            UpdateStatus(error_text, QStringLiteral("danger"));
          });
}

void MainWindow::BeginJoin(const domain::PrejoinOptions& options) {
  if (join_attempt_active_) return;
  join_error_bubble_->hide();
  join_attempt_active_ = true;
  prejoin_page_->SetBusy(true);
  UpdateStatus(QStringLiteral("正在建立会话…"), QStringLiteral("info"));
  controller_->BeginJoin(options);
}

void MainWindow::LeaveRoom() { controller_->LeaveRoom(); }

void MainWindow::ToggleMicrophone() { controller_->ToggleMic(); }
void MainWindow::ToggleCamera() { controller_->ToggleCamera(); }

void MainWindow::ToggleScreenShare() { controller_->ToggleShare(); }

void MainWindow::RequestFloor() { controller_->RequestFloor(); }

void MainWindow::ReleaseFloor() { controller_->ReleaseFloor(); }

void MainWindow::MuteAll() { controller_->MuteAll(); }

void MainWindow::GrantFloor(const QString& uid, bool allow) {
  controller_->GrantFloor(uid.toStdString(), allow);
}

void MainWindow::KickMember(const QString& uid) {
  controller_->KickMember(uid.toStdString());
}

void MainWindow::UpdateRoomPolicy(
    const domain::RoomPolicyPatch& patch) {
  controller_->UpdateRoomPolicy(patch);
}

void MainWindow::SelectRecordingDevice(const QString& device_id) {
  controller_->SelectRecordingDevice(device_id.toStdString());
}

void MainWindow::SelectPlayoutDevice(const QString& device_id) {
  controller_->SelectPlayoutDevice(device_id.toStdString());
}

void MainWindow::SelectSystemAudioDevice(const QString& device_id) {
  controller_->SelectSystemAudioDevice(device_id.toStdString());
}

void MainWindow::SelectCamera(int device_index) {
  controller_->SelectCamera(device_index);
}

void MainWindow::SelectScreenSource(const QString& source_id, bool window) {
  controller_->SelectScreenSource(source_id.toStdString(), window);
}

void MainWindow::ForceReconnect() { controller_->ForceReconnect(); }
void MainWindow::RefreshIce() { controller_->RefreshIce(); }
void MainWindow::RestartIce(const QString& pc) {
  controller_->RestartIce(pc.toStdString());
}

void MainWindow::ExportDiagnostics() {
  QString output;
  QString error;
  const QString documents =
      QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
  const QString output_dir =
      documents.isEmpty() ? QDir::homePath() : documents;
  if (application::DiagnosticsExporter::Export(
          controller_->snapshot(), DefaultLogPath(), output_dir, &output,
          &error)) {
    UpdateStatus(QStringLiteral("诊断包已导出：%1").arg(output),
                 QStringLiteral("ok"));
  } else {
    UpdateStatus(QStringLiteral("诊断包导出失败：%1").arg(error),
                 QStringLiteral("danger"));
  }
}

void MainWindow::SelectRoomTab(domain::PanelTab tab) {
  room_page_->SelectSideTab(tab);
}

void MainWindow::EnableCameraPreview() {
  auto_preview_ = true;
  if (prejoin_page_->SelectedCameraIndex() >= 0) {
    auto_preview_ = false;
    StartSelectedCameraPreview();
  }
}

bool MainWindow::StartSelectedCameraPreview() {
  const int index = prejoin_page_->SelectedCameraIndex();
  if (index < 0) {
    prejoin_page_->SetPreviewActive(false, {}, 0, 0, 0);
    prejoin_page_->SetStatus(QStringLiteral("未发现可用摄像头"),
                             QStringLiteral("warn"));
    return false;
  }
  prejoin_page_->SetPreviewPending(QStringLiteral("正在打开摄像头…"));
  UpdateStatus(QStringLiteral("正在打开摄像头…"), QStringLiteral("info"));
  const auto options = prejoin_page_->Options();
  controller_->StartCameraPreview(index, options.camera_width, options.camera_height);
  return true;
}

void MainWindow::ShowRoomPreview() {
  room_page_->SetPreviewMode(true);
  room_page_->SetState(PreviewState());
  stack_->setCurrentWidget(room_page_);
  window_controls_->raise();
}

void MainWindow::ShowRoomPreviewTab(domain::PanelTab tab) {
  ShowRoomPreview();
  room_page_->SelectSideTab(tab);
}

void MainWindow::ShowPrejoinPage() {
  stack_->setCurrentWidget(prejoin_page_);
  window_controls_->raise();
}

void MainWindow::ShowRoomPage() {
  room_page_->SetState(controller_->snapshot());
  stack_->setCurrentWidget(room_page_);
  window_controls_->raise();
}

void MainWindow::UpdateStatus(const QString& text, const QString& tone) {
  prejoin_page_->SetStatus(text, tone);
}

void MainWindow::PositionWindowControls() {
  if (window_controls_ == nullptr) return;
  window_controls_->move(width() - window_controls_->width() - 18, 18);
}

void MainWindow::resizeEvent(QResizeEvent* event) {
  FramelessWindow::resizeEvent(event);
  PositionWindowControls();
}

}  // namespace rtcwin::ui
