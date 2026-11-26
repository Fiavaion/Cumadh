#include "app/preferences/shortcut_capture_dialog.h"

#include <QKeyEvent>
#include <QLabel>
#include <QVBoxLayout>

namespace cumadh::app {

ShortcutCaptureDialog::ShortcutCaptureDialog(QWidget* parent, const QString& commandName) : QDialog(parent) {
    setWindowTitle(tr("Set Shortcut"));
    setModal(true);
    setFocusPolicy(Qt::StrongFocus);

    auto* prompt =
        new QLabel(tr("Press the new shortcut for “%1”.\nPress Esc to cancel.").arg(commandName), this);
    prompt->setWordWrap(true);
    prompt->setAlignment(Qt::AlignCenter);
    m_refusal = new QLabel(tr("Tab and Shift+Tab move between controls, so they cannot be shortcuts. "
                              "Press another key, or Esc to cancel."),
                           this);
    m_refusal->setWordWrap(true);
    m_refusal->setAlignment(Qt::AlignCenter);
    m_refusal->hide();
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(prompt);
    layout->addWidget(m_refusal);
    setAccessibleName(tr("Set shortcut for %1").arg(commandName));
    setAccessibleDescription(tr("Press the new key combination, or Esc to cancel."));
}

std::optional<QKeySequence> ShortcutCaptureDialog::capture(QWidget* parent, const QString& commandName) {
    ShortcutCaptureDialog dialog(parent, commandName);
    if (dialog.exec() != QDialog::Accepted || dialog.m_result.isEmpty()) {
        return std::nullopt;
    }
    return dialog.m_result;
}

bool ShortcutCaptureDialog::tabRefusalShown() const { return !m_refusal->isHidden(); }

void ShortcutCaptureDialog::showEvent(QShowEvent* event) {
    QDialog::showEvent(event);
    setFocus(Qt::OtherFocusReason);
}

bool ShortcutCaptureDialog::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        event->accept(); // keep the application's shortcuts from firing while recording
        return true;
    }
    if (event->type() != QEvent::KeyPress) {
        return QDialog::event(event);
    }
    const auto* key = static_cast<QKeyEvent*>(event);
    int code = key->key();
    Qt::KeyboardModifiers modifiers =
        key->modifiers() &
        (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::KeypadModifier);
    switch (code) {
    case Qt::Key_Shift:
    case Qt::Key_Control:
    case Qt::Key_Alt:
    case Qt::Key_AltGr:
    case Qt::Key_Meta:
    case Qt::Key_CapsLock:
    case Qt::Key_NumLock:
    case Qt::Key_unknown: return true; // wait for the key that completes the chord
    case Qt::Key_Escape:
        if (modifiers == Qt::NoModifier) {
            reject();
            return true;
        }
        break;
    case Qt::Key_Tab:
    case Qt::Key_Backtab: // Shift+Tab arrives as Backtab
        if ((modifiers & ~(Qt::ShiftModifier | Qt::KeypadModifier)) == Qt::NoModifier) {
            m_refusal->show(); // plain Tab / Shift+Tab: keep them for moving focus
            return true;
        }
        if (code == Qt::Key_Backtab) {
            code = Qt::Key_Tab;
            modifiers |= Qt::ShiftModifier;
        }
        break;
    default: break;
    }
    m_result = QKeySequence(QKeyCombination(modifiers, static_cast<Qt::Key>(code)));
    accept();
    return true;
}

} // namespace cumadh::app
