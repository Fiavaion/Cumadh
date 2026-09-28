#include "app/widget_keys.h"

#include <QKeyEvent>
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

} // namespace

void keepKeysForWidgets(QWidget* root) {
    auto* filter = new KeepKeysFilter(root);
    for (QWidget* widget : root->findChildren<QWidget*>()) {
        if (widget->focusPolicy() != Qt::NoFocus) {
            widget->installEventFilter(filter);
        }
    }
}

} // namespace cre::app
