#include "app/widget_keys.h"

#include <QKeyEvent>
#include <QLabel>
#include <QObject>
#include <QWidget>

namespace cre::app {
namespace {

class KeepKeysFilter final : public QObject {
  public:
    using QObject::QObject;

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::ShortcutOverride) {
            const auto* key = static_cast<QKeyEvent*>(event);
            const Qt::KeyboardModifiers commandModifiers =
                Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier;
            if (!(key->modifiers() & commandModifiers)) {
                event->accept(); // the focused widget gets this key as a normal key press
                return true;
            }
        }
        return QObject::eventFilter(watched, event);
    }
};

constexpr const char* kFocusFrameProperty = "creFocusFrame";

} // namespace

void keepKeysForWidgets(QWidget* root) {
    auto* filter = new KeepKeysFilter(root);
    for (QWidget* widget : root->findChildren<QWidget*>()) {
        if (widget->focusPolicy() != Qt::NoFocus) {
            widget->installEventFilter(filter);
        }
    }
}

void makeKeyboardReadable(QLabel* label) {
    label->setTextInteractionFlags(Qt::TextSelectableByKeyboard | Qt::TextSelectableByMouse);
    label->setFocusPolicy(Qt::StrongFocus);
    label->setStyleSheet(QStringLiteral("QLabel { border: 2px solid transparent; padding: 1px; }"
                                        "QLabel:focus { border-color: palette(highlight); }"));
    label->setProperty(kFocusFrameProperty, true);
}

bool hasFocusFrame(const QLabel* label) { return label->property(kFocusFrameProperty).toBool(); }

} // namespace cre::app
