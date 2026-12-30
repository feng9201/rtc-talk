// Copyright (c) 2026 rtc-rk-win contributors.
/** @file diagnostics_panel.cpp
 *  @brief No SDK calls or log copying; only allowlisted cached state export.
 */
#include "diagnostics_panel.h"
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>
#include <chrono>
#include <exception>
#include <future>
#include "capture_projection.h"
#include "desktop/theme.h"
#include "rtc_client/frontend/diagnostics.h"
namespace rtc_client::ui {
class DiagnosticsPanel::Impl final {
 public:
  Impl(QWidget* owner, Workspace& view) {
    auto* layout = static_cast<QVBoxLayout*>(view.diagnostics->layout());
    video_ = new QLabel(view.diagnostics);
    video_->setObjectName("diagnostics-video");
    video_->setWordWrap(true);
    video_->setTextFormat(Qt::PlainText);
    layout->insertWidget(layout->count() - 1, video_);
    capture_ = new QLabel(view.diagnostics);
    capture_->setObjectName("diagnostics-capture");
    capture_->setWordWrap(true);
    capture_->setTextFormat(Qt::PlainText);
    layout->insertWidget(layout->count() - 1, capture_);
    resources_ = new QLabel(view.diagnostics);
    resources_->setObjectName("diagnostics-resources");
    resources_->setWordWrap(true);
    resources_->setTextFormat(Qt::PlainText);
    layout->insertWidget(layout->count() - 1, resources_);
    auto* version =
        new QLabel(QString::fromStdString(frontend::DiagnosticVersion()),
                   view.diagnostics);
    version->setObjectName("diagnostics-version");
    version->setWordWrap(true);
    version->setTextFormat(Qt::PlainText);
    layout->insertWidget(layout->count() - 1, version);
    export_ = theme::Button(QStringLiteral("导出脱敏诊断"), "default",
                            view.diagnostics);
    export_->setObjectName("diagnostics-export");
    layout->insertWidget(layout->count() - 1, export_);
    result_ = new QLabel(
        QStringLiteral(
            "仅导出版本及数值状态，不含Token、成员/设备标识、信令或媒体。"),
        view.diagnostics);
    result_->setObjectName("diagnostics-export-result");
    result_->setWordWrap(true);
    result_->setTextFormat(Qt::PlainText);
    layout->insertWidget(layout->count() - 1, result_);
    chooser_ =
        new QFileDialog(owner, QStringLiteral("导出诊断"), QDir::tempPath());
    chooser_->setObjectName("DiagnosticExportChooser");
    chooser_->setAcceptMode(QFileDialog::AcceptSave);
    chooser_->setFileMode(QFileDialog::AnyFile);
    chooser_->setNameFilter(QStringLiteral("JSON (*.json)"));
    chooser_->setDefaultSuffix("json");
    chooser_->setOption(QFileDialog::DontConfirmOverwrite, true);
    chooser_->setWindowModality(Qt::WindowModal);
    QObject::connect(export_, &QPushButton::clicked, chooser_, [this] {
      if (busy() || closing_)
        return;
      try {
        pending_ = frontend::BuildDiagnosticReport(snapshot_);
      } catch (const std::exception&) {
        result_->setText(QStringLiteral("无法生成诊断，请稍后重试。"));
        return;
      }
      choosing_ = true;
      export_->setEnabled(false);
      chooser_->selectFile(
          "rtc-diagnostics-" +
          QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss") +
          ".json");
      chooser_->open();
    });
    QObject::connect(chooser_, &QDialog::rejected, chooser_, [this] {
      choosing_ = false;
      pending_.clear();
      export_->setEnabled(!closing_ && !busy());
    });
    QObject::connect(chooser_, &QDialog::accepted, chooser_, [this] {
      choosing_ = false;
      const auto files = chooser_->selectedFiles();
      if (closing_ || files.size() != 1) {
        pending_.clear();
        return;
      }
      destination_ = files.front();
      try {
        future_ = std::async(
            std::launch::async, [filename = destination_.toStdString(),
                                 report = std::move(pending_)] {
              return frontend::ExportDiagnosticReport(filename, report);
            });
        result_->setText(QStringLiteral("正在导出诊断…"));
      } catch (const std::exception&) {
        result_->setText(QStringLiteral("无法启动导出，请稍后重试。"));
      }
    });
  }
  ~Impl() { delete chooser_; }
  bool busy() const { return choosing_ || future_.valid(); }
  void Refresh(const frontend::FrontendSnapshot& state, bool closing) {
    snapshot_ = state;
    closing_ = closing;
    if (closing_ && choosing_)
      chooser_->reject();
    if (future_.valid() && future_.wait_for(std::chrono::milliseconds(0)) ==
                               std::future_status::ready) {
      auto error = frontend::DiagnosticExportError::kWrite;
      try {
        error = future_.get();
      } catch (const std::exception&) {
      }
      result_->setText(
          error == frontend::DiagnosticExportError::kNone
              ? QStringLiteral("诊断已导出：%1").arg(destination_)
              : error == frontend::DiagnosticExportError::kExists
                    ? QStringLiteral("文件已存在，未覆盖。请使用新文件名。")
                    : QStringLiteral(
                          "未能确认导出成功，请检查目标目录及权限。"));
    }
    export_->setEnabled(!closing_ && !busy());
    capture_->setText(CaptureSummary(state));
    const auto& v = state.video;
    const bool available =
        v.enabled && v.report_received && v.inbound_available;
    video_->setText(
        !v.enabled ? QStringLiteral("视频：未启用或已回收")
                   : QStringLiteral("视频：选流 %1 路，入站流 %2\n解码输出 "
                                    "%3，解码错误 %4\n显示提交 %5，场景错误 %6")
                         .arg(v.route_count)
                         .arg(available ? QString::number(v.inbound_streams)
                                        : QStringLiteral("不可用"))
                         .arg(v.decoder_outputs)
                         .arg(v.decoder_faults)
                         .arg(v.submitted_frames)
                         .arg(v.scene_error));
    resources_->setText(
        QStringLiteral("资源：信令%1，音频%2\n重连尝试：%3；上次恢复错误：%4")
            .arg(state.session.transport_closed ? QStringLiteral("已关闭")
                                                : QStringLiteral("使用中"))
            .arg(state.audio.resources_closed ? QStringLiteral("已释放")
                                              : QStringLiteral("使用中"))
            .arg(state.recovery_attempt)
            .arg(state.recovery_error));
  }

 private:
  QLabel *video_, *capture_, *resources_, *result_;
  QPushButton* export_;
  QFileDialog* chooser_;
  frontend::FrontendSnapshot snapshot_;
  std::future<frontend::DiagnosticExportError> future_;
  QString destination_;
  std::string pending_;
  bool choosing_ = false, closing_ = false;
};
DiagnosticsPanel::DiagnosticsPanel(QWidget* owner, Workspace& view)
    : impl_(std::make_unique<Impl>(owner, view)) {}
DiagnosticsPanel::~DiagnosticsPanel() = default;
void DiagnosticsPanel::Refresh(const frontend::FrontendSnapshot& state,
                               bool closing) {
  impl_->Refresh(state, closing);
}
bool DiagnosticsPanel::busy() const {
  return impl_->busy();
}
}  // namespace rtc_client::ui
