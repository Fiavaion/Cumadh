#include "app/hotkey_focus_checks.h"

#include "app/hotkeys.h"
#include "app/main_window.h"
#include "app/project_controller.h"
#include "app/stroke_controller.h"
#include "app/symmetry_controller.h"
#include "app/viewport/vulkan_viewport.h"

#include <QAction>
#include <QApplication>
#include <QDockWidget>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QScrollArea>
#include <QSpinBox>
#include <QToolButton>
#include <QWindow>

// QWindowSystemInterface is Qt's (semi-public, "qpa") entry point for platform input.
#include <qpa/qwindowsysteminterface.h>

// Qt Test's input injection, exported by QtGui (see smoke_nav.cpp).
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button, QEvent::Type type,
                                      Qt::KeyboardModifiers modifiers, int timestamp);
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text = QString(),
                                    bool autorepeat = false, ushort count = 1);

namespace cre::app {
namespace {

int g_timestamp = 1000000; // increasing, and far apart, so no two clicks read as a double click

void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

QString focusName() {
    const QWidget* focus = QApplication::focusWidget();
    return focus == nullptr ? QStringLiteral("nothing")
                            : QString::fromLatin1(focus->metaObject()->className());
}

} // namespace

QToolButton* trayButton(MainWindow* window, const QString& actionId) {
    QAction* action = window->hotkeys()->action(actionId);
    auto* dock = window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"));
    if (action == nullptr || dock == nullptr) {
        return nullptr;
    }
    for (QToolButton* button : dock->findChildren<QToolButton*>()) {
        if (button->defaultAction() == action) {
            return button;
        }
    }
    return nullptr;
}

void clickLikeUser(QWidget* widget) {
    QWidget* top = widget->window();
    QWindow* window = top->windowHandle();
    if (window == nullptr) {
        return;
    }
    QWindowSystemInterface::handleFocusWindowChanged(window, Qt::ActiveWindowFocusReason);
    QWindowSystemInterface::flushWindowSystemEvents();
    settle();
    const QPointF local = widget->mapTo(top, widget->rect().center());
    const QPointF global = top->mapToGlobal(local);
    g_timestamp += 1000;
    qt_handleMouseEvent(window, local, global, Qt::NoButton, Qt::NoButton, QEvent::MouseMove, Qt::NoModifier,
                        g_timestamp);
    qt_handleMouseEvent(window, local, global, Qt::LeftButton, Qt::LeftButton, QEvent::MouseButtonPress,
                        Qt::NoModifier, g_timestamp + 10);
    qt_handleMouseEvent(window, local, global, Qt::NoButton, Qt::LeftButton, QEvent::MouseButtonRelease,
                        Qt::NoModifier, g_timestamp + 60);
    QWindowSystemInterface::flushWindowSystemEvents();
    settle();
}

void pressLikeUser(int key, const QString& text, Qt::KeyboardModifiers modifiers) {
    QWindow* focus = QGuiApplication::focusWindow();
    if (focus == nullptr) {
        return;
    }
    qt_handleKeyEvent(focus, QEvent::KeyPress, key, modifiers, text);
    qt_handleKeyEvent(focus, QEvent::KeyRelease, key, modifiers, text);
    settle();
}

void checkHotkeysAfterPanelClick(MainWindow* window, QStringList& notes, QStringList& failures) {
    const QString where = QStringLiteral("hotkeys after a click");
    QToolButton* button = trayButton(window, QStringLiteral("brush.sculpt"));
    QAction* adjustSize = window->hotkeys()->action(QStringLiteral("brush.adjustSize"));
    QAction* wireframe = window->hotkeys()->action(QStringLiteral("view.wireframe"));
    auto* dock = window->findChild<QDockWidget*>(QStringLiteral("dock.sculptTools"));
    if (button == nullptr || adjustSize == nullptr || wireframe == nullptr || dock == nullptr) {
        failures << QStringLiteral("%1: no Sculpt tray button or hotkey actions").arg(where);
        return;
    }
    dock->show();
    dock->raise();
    settle();
    StrokeController* strokes = window->strokes();
    SymmetryController* symmetry = window->symmetry();
    const bool modifiedBefore = window->project()->isModified();
    const SymmetryController::Choice mirrorBefore = symmetry->choice();
    const bool wireframeBefore = wireframe->isChecked();
    int sizeArmed = 0;
    const QMetaObject::Connection counting =
        QObject::connect(adjustSize, &QAction::triggered, [&sizeArmed] { ++sizeArmed; });

    // The B1 path: a click on a tray button gives it the keyboard focus...
    clickLikeUser(button);
    if (QApplication::focusWidget() != button) {
        failures << QStringLiteral("%1: clicking the Sculpt button did not focus it (focus on %2), so the "
                                   "check proves nothing")
                        .arg(where, focusName());
    }
    // ...and then the single-key hotkeys still work.
    pressLikeUser(Qt::Key_B, QStringLiteral("b"));
    if (sizeArmed != 1) {
        failures << QStringLiteral("%1: B after clicking the Sculpt button did not arm Adjust Brush Size "
                                   "(%2 times)")
                        .arg(where)
                        .arg(sizeArmed);
    }
    // Disarm (Escape in the viewport), so the next drag in a later check sculpts or navigates.
    QKeyEvent escape(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
    QCoreApplication::sendEvent(window->viewport(), &escape);
    pressLikeUser(Qt::Key_W, QStringLiteral("w"));
    if (wireframe->isChecked() == wireframeBefore) {
        failures << QStringLiteral("%1: W after clicking the Sculpt button did not toggle the wireframe")
                        .arg(where);
    }
    pressLikeUser(Qt::Key_W, QStringLiteral("w"));
    pressLikeUser(Qt::Key_X, QStringLiteral("x"));
    if (symmetry->choice() == mirrorBefore) {
        failures << QStringLiteral("%1: X after clicking the Sculpt button did not toggle the X mirror")
                        .arg(where);
    }
    symmetry->setChoice(mirrorBefore);
    wireframe->setChecked(wireframeBefore);
    if (strokes->strokeInProgress() || window->project()->isModified() != modifiedBefore) {
        failures << QStringLiteral("%1: the keys started a stroke or changed the scene").arg(where);
    }

    // A clicked spin box takes what is typed: digits (1..9 recall camera bookmarks) and B.
    QSpinBox* size = nullptr;
    for (QSpinBox* box : dock->findChildren<QSpinBox*>()) {
        if (box->isVisible() && box->value() == static_cast<int>(strokes->activePreset().size)) {
            size = box;
            break;
        }
    }
    if (size == nullptr) {
        failures << QStringLiteral("%1: no visible brush size box").arg(where);
    } else {
        const float sizeBefore = strokes->activePreset().size;
        for (QWidget* parent = size->parentWidget(); parent != nullptr; parent = parent->parentWidget()) {
            if (auto* scroll = qobject_cast<QScrollArea*>(parent)) {
                scroll->ensureWidgetVisible(size); // the settings scroll under the tray
                settle();
                break;
            }
        }
        clickLikeUser(size);
        // The spin box hands its focus to its line edit (its focus proxy).
        QWidget* focus = QApplication::focusWidget();
        if (focus == nullptr || (focus != size && !size->isAncestorOf(focus))) {
            const QWidget* under =
                size->window()->childAt(size->mapTo(size->window(), size->rect().center()));
            failures << QStringLiteral("%1: clicking the size box did not focus it (focus on %2, under the "
                                       "click %3)")
                            .arg(where, focusName(),
                                 under == nullptr ? QStringLiteral("nothing")
                                                  : QString::fromLatin1(under->metaObject()->className()));
        }
        size->selectAll();
        const int armedBefore = sizeArmed;
        pressLikeUser(Qt::Key_7, QStringLiteral("7"));
        pressLikeUser(Qt::Key_3, QStringLiteral("3"));
        pressLikeUser(Qt::Key_B, QStringLiteral("b"));
        if (size->value() != 73 || strokes->activePreset().size != 73.0f) {
            failures << QStringLiteral("%1: typing 7, 3 into the size box gave %2 (size %3), not 73")
                            .arg(where)
                            .arg(size->value())
                            .arg(strokes->activePreset().size);
        }
        if (sizeArmed != armedBefore) {
            failures << QStringLiteral("%1: B typed into the size box armed Adjust Brush Size").arg(where);
        }
        strokes->setSize(sizeBefore);
    }
    QObject::disconnect(counting);
    if (QWidget* central = window->centralWidget()) {
        central->setFocus(Qt::OtherFocusReason); // the steps after this send keys to the viewport
    }
    settle();
    notes << QStringLiteral(
                 "%1: B, W, X reached their commands from a focused tray button; 7, 3, B went into "
                 "the size box")
                 .arg(where);
}

} // namespace cre::app
