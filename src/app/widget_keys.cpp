#include "app/widget_keys.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAbstractSlider>
#include <QAbstractSpinBox>
#include <QComboBox>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QObject>
#include <QPlainTextEdit>
#include <QTabBar>
#include <QTextEdit>
#include <QWidget>

#include <initializer_list>

namespace cumadh::app {
namespace {

bool isOneOf(int key, std::initializer_list<int> keys) {
    for (const int candidate : keys) {
        if (key == candidate) {
            return true;
        }
    }
    return false;
}

// A widget that takes typed text or values: every printable key belongs to it.
bool takesTyping(const QWidget* widget) {
    if (qobject_cast<const QLineEdit*>(widget) != nullptr ||
        qobject_cast<const QAbstractSpinBox*>(widget) != nullptr ||
        qobject_cast<const QKeySequenceEdit*>(widget) != nullptr) {
        return true;
    }
    if (const auto* combo = qobject_cast<const QComboBox*>(widget)) {
        return combo->isEditable();
    }
    if (const auto* text = qobject_cast<const QTextEdit*>(widget)) {
        return !text->isReadOnly();
    }
    if (const auto* text = qobject_cast<const QPlainTextEdit*>(widget)) {
        return !text->isReadOnly();
    }
    return false;
}

class KeepKeysFilter final : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::ShortcutOverride) {
            const auto* key = static_cast<QKeyEvent*>(event);
            if (widgetTakesKey(qobject_cast<QWidget*>(watched), key)) {
                event->accept(); // the focused widget gets this key as a normal key press
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }
};

class SpinBoxDeselect final : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::FocusOut &&
            static_cast<QFocusEvent*>(event)->reason() != Qt::PopupFocusReason) {
            // Qt sends the focus change to the spin box, which hands it to its text field by a
            // direct call that event filters do not see; a field focused on its own gets it too.
            QLineEdit* edit = nullptr;
            if (auto* box = qobject_cast<QAbstractSpinBox*>(watched)) {
                edit = box->findChild<QLineEdit*>();
            } else if (auto* field = qobject_cast<QLineEdit*>(watched);
                       field != nullptr &&
                       qobject_cast<QAbstractSpinBox*>(field->parentWidget()) != nullptr) {
                edit = field;
            }
            if (edit != nullptr) {
                edit->deselect();
            }
        }
        return QObject::eventFilter(watched, event);
    }
};

constexpr const char* kFocusFrameProperty = "cumadhFocusFrame";

} // namespace

bool widgetTakesKey(const QWidget* widget, const QKeyEvent* event) {
    const Qt::KeyboardModifiers commandModifiers = Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
    if (widget == nullptr || (event->modifiers() & commandModifiers)) {
        return false;
    }
    const int key = event->key();
    if (key == Qt::Key_Tab || key == Qt::Key_Backtab) {
        return true; // focus moves on: never a keyboard trap
    }
    if (key == Qt::Key_PageUp || key == Qt::Key_PageDown) {
        // §8: Page Up/Down step the subdivision level wherever the focus is (QA 2026-10: after
        // a click on the Strength slider, Page Down moved the slider). A slider, spin box or
        // list still moves with its arrows; only a multi-line text box, which scrolls by
        // pages while typing, keeps them. An unbound Page key still reaches the control.
        return takesTyping(widget) && (qobject_cast<const QTextEdit*>(widget) != nullptr ||
                                       qobject_cast<const QPlainTextEdit*>(widget) != nullptr);
    }
    if (takesTyping(widget)) {
        return true;
    }
    if (key == Qt::Key_Space && (event->modifiers() & Qt::ShiftModifier)) {
        return false; // Shift+Space is the quick popup's key; plain Space presses the button
    }
    const bool press = isOneOf(key, {Qt::Key_Space, Qt::Key_Select, Qt::Key_Return, Qt::Key_Enter});
    const bool arrow = isOneOf(key, {Qt::Key_Left, Qt::Key_Right, Qt::Key_Up, Qt::Key_Down});
    const bool ends = isOneOf(key, {Qt::Key_Home, Qt::Key_End});
    if (qobject_cast<const QAbstractButton*>(widget) != nullptr) { // push, tool, check and radio buttons
        return press || arrow;
    }
    if (qobject_cast<const QAbstractSlider*>(widget) != nullptr) {
        return arrow || ends;
    }
    if (qobject_cast<const QTabBar*>(widget) != nullptr) {
        return arrow || ends;
    }
    if (qobject_cast<const QComboBox*>(widget) != nullptr) { // not editable (see takesTyping)
        return press || arrow || ends || key == Qt::Key_F4;
    }
    if (qobject_cast<const QAbstractItemView*>(widget) != nullptr) {
        return press || arrow || ends || key == Qt::Key_F2 || key == Qt::Key_Delete;
    }
    if (qobject_cast<const QLabel*>(widget) != nullptr) { // makeKeyboardReadable: the caret moves
        return arrow || ends;
    }
    // Cumadh's own controls (the falloff curve editor: arrows choose a point, Insert, +, =, -,
    // Delete and Backspace add and remove points).
    return press || arrow || ends ||
           isOneOf(key, {Qt::Key_Insert, Qt::Key_Delete, Qt::Key_Backspace, Qt::Key_Plus, Qt::Key_Minus,
                         Qt::Key_Equal});
}

void keepKeysForWidgets(QWidget* root) {
    auto* filter = new KeepKeysFilter(root);
    for (QWidget* widget : root->findChildren<QWidget*>()) {
        if (widget->focusPolicy() != Qt::NoFocus) {
            widget->installEventFilter(filter);
        }
    }
}

void deselectSpinBoxesOnFocusOut(QObject* application) {
    application->installEventFilter(new SpinBoxDeselect(application));
}

void makeKeyboardReadable(QLabel* label) {
    label->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    label->setFocusPolicy(Qt::StrongFocus);
    label->setStyleSheet(QStringLiteral("QLabel { border: 2px solid transparent; padding: 1px; }"
                                        "QLabel:focus { border-color: palette(highlight); }"));
    label->setProperty(kFocusFrameProperty, true);
}

bool hasFocusFrame(const QLabel* label) { return label->property(kFocusFrameProperty).toBool(); }

} // namespace cumadh::app
