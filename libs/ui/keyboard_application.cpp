// Copyright (c) 2026 rtc-rk-win contributors.
/** @file keyboard_application.cpp
 *  @brief Child-widget keyboard: target-safe events, numeric and pinyin input.
 */
#include "rtc_client/ui/keyboard_application.h"

#include <QAbstractSpinBox>
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QList>
#include <QPoint>
#include <QPointer>
#include <QPushButton>
#include <QStringList>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QVariant>
#include <QWidget>
#include <algorithm>
#include <cstddef>
#include <memory>
#include <utility>
#include "pinyinime.h"

namespace rtc_client::ui {
namespace {
class Pinyin final {
 public:
  ~Pinyin() { Close(); }
  void SetDictionary(QString filename) {
    Close();
    dictionary_ = std::move(filename);
  }
  bool Open() {
    if (opened_) {
      return true;
    }
    if (!QFileInfo(dictionary_).isReadable() || !temporary_.isValid()) {
      return false;
    }
    opened_ = ime_pinyin::im_open_decoder(
        dictionary_.toUtf8().constData(),
        (temporary_.path() + "/user.dat").toUtf8().constData());
    if (!opened_) {
      ime_pinyin::im_close_decoder();
    }
    return opened_;
  }
  void Reset() {
    if (opened_) {
      ime_pinyin::im_reset_search();
    }
  }
  std::size_t Search(const QString& text) {
    if (!opened_) {
      return 0;
    }
    Reset();
    const auto latin = text.toLatin1();
    return std::min<std::size_t>(
        1024, ime_pinyin::im_search(latin.constData(),
                                    static_cast<std::size_t>(latin.size())));
  }
  QString Candidate(std::size_t index) {
    ime_pinyin::char16 buffer[256]{};
    if (!opened_ || !ime_pinyin::im_get_candidate(index, buffer, 256)) {
      return {};
    }
    buffer[255] = 0;
    return QString::fromUtf16(buffer);
  }

 private:
  void Close() {
    if (opened_) {
      ime_pinyin::im_close_decoder();
      opened_ = false;
    }
  }
  QString dictionary_ = QStringLiteral("/system/font/dict/dict_pinyin.dat");
  QTemporaryDir temporary_{QDir::tempPath() + "/rtc-keyboard-XXXXXX"};
  bool opened_ = false;
};

class KeyboardPanel final : public QFrame {
 public:
  KeyboardPanel(QLineEdit* target, bool numeric, Pinyin& pinyin)
      : QFrame(target->window()), target_(target), pinyin_(pinyin) {
    setObjectName("virtual-keyboard");
    setFrameShape(QFrame::StyledPanel);
    setAutoFillBackground(true);
    setFocusPolicy(Qt::NoFocus);
    setStyleSheet(
        "QFrame#virtual-keyboard { background:#11171d;color:#e8edf2; "
        "border:2px solid "
        "#59636e; } QPushButton { min-height:32px; font-size:18px; }");
    auto* layout = new QVBoxLayout(this);
    composition_ = new QLabel(this);
    composition_->setObjectName("keyboard-composition");
    layout->addWidget(composition_);
    auto* candidates = new QHBoxLayout;
    previous_ = Button("‹", "keyboard-previous", candidates);
    connect(previous_, &QPushButton::clicked, this, [this] {
      if (page_ >= 5) {
        page_ -= 5;
        ShowCandidates();
      }
    });
    for (int index = 0; index < 5; ++index) {
      auto* button = Button("", "keyboard-candidate-" + QString::number(index),
                            candidates);
      candidates_.push_back(button);
      connect(button, &QPushButton::clicked, this, [this, index] {
        Commit(pinyin_.Candidate(page_ + static_cast<std::size_t>(index)));
        ClearComposition();
      });
    }
    next_ = Button("›", "keyboard-next", candidates);
    connect(next_, &QPushButton::clicked, this, [this] {
      if (page_ + 5 < count_) {
        page_ += 5;
        ShowCandidates();
      }
    });
    layout->addLayout(candidates);
    grid_ = new QGridLayout;
    layout->addLayout(grid_);
    numeric_ = numeric;
    BuildKeys();
    auto* controls = new QHBoxLayout;
    shift_button_ = Button("Shift", "keyboard-shift", controls);
    connect(shift_button_, &QPushButton::clicked, this, [this] {
      shift_ = !shift_;
      BuildKeys();
    });
    symbols_button_ = Button("符号", "keyboard-symbols", controls);
    connect(symbols_button_, &QPushButton::clicked, this, [this] {
      symbols_ = !symbols_;
      BuildKeys();
    });
    auto* language = Button("中/En", "keyboard-language", controls);
    language->setEnabled(!numeric && target->echoMode() == QLineEdit::Normal &&
                         !target->property("Sensitive").toBool());
    connect(language, &QPushButton::clicked, this, [this, language] {
      if (!chinese_ && !pinyin_.Open()) {
        language->setToolTip(QStringLiteral("拼音词库不可用"));
        composition_->setText(QStringLiteral("拼音词库不可用"));
        composition_->show();
        return;
      }
      chinese_ = !chinese_;
      ClearComposition();
      language->setText(chinese_ ? "中文" : "En");
    });
    auto* backspace = Button("退格", "keyboard-backspace", controls);
    connect(backspace, &QPushButton::clicked, this, [this] {
      if (!composing_.isEmpty()) {
        composing_.chop(1);
        Search();
      } else {
        SendKey(Qt::Key_Backspace);
      }
    });
    auto* space = Button("空格", "keyboard-space", controls);
    connect(space, &QPushButton::clicked, this, [this] {
      if (!composing_.isEmpty()) {
        Commit(count_ ? pinyin_.Candidate(0) : composing_);
        ClearComposition();
      } else {
        Commit(" ");
      }
    });
    auto* enter = Button("完成", "keyboard-enter", controls);
    connect(enter, &QPushButton::clicked, this, [this] {
      if (!composing_.isEmpty()) {
        Commit(composing_);
        ClearComposition();
      } else {
        hide();
      }
    });
    layout->addLayout(controls);
    shift_button_->setVisible(!numeric);
    symbols_button_->setVisible(!numeric);
    space->setVisible(!numeric);
    ClearComposition();
    auto* owner = target->window();
    setFixedSize(std::min(owner->width(), numeric ? 450 : 900),
                 std::min(owner->height(), numeric ? 300 : 360));
    QPoint position = target->mapTo(owner, QPoint(0, target->height()));
    if (position.y() + height() > owner->height()) {
      position.setY(position.y() - target->height() - height());
    }
    position.setX(
        std::clamp(position.x(), 0, std::max(0, owner->width() - width())));
    position.setY(
        std::clamp(position.y(), 0, std::max(0, owner->height() - height())));
    move(position);
    target->setFocus();
  }
  QLineEdit* target() const { return target_.data(); }

 private:
  QPushButton* Button(const QString& text, const QString& name,
                      QHBoxLayout* layout) {
    auto* button = new QPushButton(text, this);
    button->setObjectName(name);
    button->setFocusPolicy(Qt::NoFocus);
    layout->addWidget(button);
    return button;
  }
  bool CanEdit() const {
    return target_ && target_->isVisible() && target_->isEnabled() &&
           !target_->isReadOnly();
  }
  void Commit(const QString& text) {
    if (!CanEdit() || text.isEmpty()) {
      return;
    }
    QInputMethodEvent input;
    input.setCommitString(text);
    QApplication::sendEvent(target_, &input);
  }
  void SendKey(int key) {
    if (!CanEdit()) {
      return;
    }
    QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier);
    QApplication::sendEvent(target_, &press);
    if (!target_) {
      return;
    }
    QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier);
    QApplication::sendEvent(target_, &release);
  }
  void Search() {
    page_ = 0;
    count_ = composing_.isEmpty() ? 0 : pinyin_.Search(composing_);
    ShowCandidates();
  }
  void ClearComposition() {
    composing_.clear();
    page_ = count_ = 0;
    pinyin_.Reset();
    ShowCandidates();
  }
  void ShowCandidates() {
    composition_->setText(composing_);
    for (int index = 0; index < candidates_.size(); ++index) {
      const auto candidate = page_ + static_cast<std::size_t>(index);
      candidates_[index]->setText(
          candidate < count_ ? pinyin_.Candidate(candidate) : QString());
      candidates_[index]->setEnabled(candidate < count_);
      candidates_[index]->setVisible(chinese_);
    }
    previous_->setVisible(chinese_);
    next_->setVisible(chinese_);
    previous_->setEnabled(page_ > 0);
    next_->setEnabled(page_ + 5 < count_);
    composition_->setVisible(chinese_);
  }
  void BuildKeys() {
    while (auto* item = grid_->takeAt(0)) {
      delete item->widget();
      delete item;
    }
    const QStringList rows =
        numeric_ ? QStringList{"123", "456", "789", "0.-"}
                 : symbols_ ? QStringList{"!@#$%^&*()", "-_=+[]{}:/",
                                          "\\;,.?<>|~", "'\"`"}
                            : QStringList{"1234567890", "qwertyuiop",
                                          "asdfghjkl", "zxcvbnm"};
    for (int row = 0; row < rows.size(); ++row) {
      for (int column = 0; column < rows[row].size(); ++column) {
        QString value = rows[row].mid(column, 1);
        if (shift_ && !symbols_) {
          value = value.toUpper();
        }
        auto* button = new QPushButton(value == "&" ? "&&" : value, this);
        button->setObjectName("keyboard-key-" + value);
        button->setFocusPolicy(Qt::NoFocus);
        grid_->addWidget(button, row, column);
        connect(button, &QPushButton::clicked, this, [this, value] {
          const auto character = value.at(0);
          if (chinese_ && character.isLetter() && composing_.size() < 64) {
            composing_ += value.toLower();
            Search();
          } else if (composing_.isEmpty()) {
            Commit(value);
          }
        });
      }
    }
  }
  QPointer<QLineEdit> target_;
  Pinyin& pinyin_;
  QGridLayout* grid_ = nullptr;
  QLabel* composition_ = nullptr;
  QPushButton *previous_ = nullptr, *next_ = nullptr, *shift_button_ = nullptr,
              *symbols_button_ = nullptr;
  QList<QPushButton*> candidates_;
  QString composing_;
  std::size_t page_ = 0, count_ = 0;
  bool numeric_ = false, shift_ = false, symbols_ = false, chinese_ = false;
};
}  // namespace

class KeyboardApplication::Impl final {
 public:
  void Close() {
    auto panel = panel_;
    panel_.clear();
    if (panel) {
      panel->hide();
      panel->deleteLater();
    }
  }
  void Inspect(QObject* object, QEvent* event) {
    auto* widget = qobject_cast<QWidget*>(object);
    if (panel_ &&
        (!panel_->target() || !panel_->target()->isEnabled() ||
         !panel_->target()->isVisible() || panel_->target()->isReadOnly())) {
      Close();
    }
    const bool press = event->type() == QEvent::MouseButtonPress;
    const bool double_click = event->type() == QEvent::MouseButtonDblClick;
    if (!widget || (!press && !double_click)) {
      return;
    }
    if (panel_ && (widget == panel_ || panel_->isAncestorOf(widget))) {
      return;
    }
    auto* editor = qobject_cast<QLineEdit*>(widget);
    if (!editor || !editor->isEnabled() || editor->isReadOnly()) {
      Close();
      return;
    }
    if (editor->property("Double").toBool() && !double_click) {
      Close();
      return;
    }
    if (panel_ && panel_->target() == editor) {
      panel_->show();
      panel_->raise();
      return;
    }
    Close();
    panel_ = new KeyboardPanel(
        editor,
        editor->property("Number").toBool() ||
            qobject_cast<QAbstractSpinBox*>(editor->parentWidget()),
        pinyin_);
    panel_->show();
    panel_->raise();
  }
  Pinyin pinyin_;

 private:
  QPointer<KeyboardPanel> panel_;
};
KeyboardApplication::KeyboardApplication(int& argc, char** argv)
    : QApplication(argc, argv), impl_(std::make_unique<Impl>()) {}
KeyboardApplication::~KeyboardApplication() {
  impl_->Close();
}
bool KeyboardApplication::notify(QObject* object, QEvent* event) {
  if (impl_ && object && event) {
    impl_->Inspect(object, event);
    if (event->type() == QEvent::ContextMenu &&
        qobject_cast<QLineEdit*>(object)) {
      return true;
    }
  }
  return QApplication::notify(object, event);
}
void KeyboardApplication::SetKeyboardDictionary(QString filename) {
  impl_->Close();
  impl_->pinyin_.SetDictionary(std::move(filename));
}
}  // namespace rtc_client::ui
