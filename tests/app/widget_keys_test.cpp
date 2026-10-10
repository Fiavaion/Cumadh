// Which keys a focused panel control keeps from the window's single-key hotkeys
// (src/app/widget_keys.h; MUDBOX_PARITY §8; QA 2026-10 B1: after a click on a tool tray
// button the first B, W or X was kept by the button and the hotkey never fired).

#include "app/widget_keys.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

namespace {

// True if `widget`'s filter keeps the key: Qt then delivers it to the widget instead of
// trying the window's shortcuts.
bool keeps(QWidget* widget, int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
           const QString& text = QString()) {
    QKeyEvent override(QEvent::ShortcutOverride, key, modifiers, text);
    override.ignore();
    QCoreApplication::sendEvent(widget, &override);
    return override.isAccepted();
}

struct Panel {
    QWidget root;
    QToolButton* tool = new QToolButton(&root);
    QPushButton* push = new QPushButton(QStringLiteral("Press"), &root);
    QCheckBox* check = new QCheckBox(QStringLiteral("Check"), &root);
    QSlider* slider = new QSlider(Qt::Horizontal, &root);
    QSpinBox* spin = new QSpinBox(&root);
    QLineEdit* line = new QLineEdit(&root);
    QListWidget* list = new QListWidget(&root);
    QComboBox* choice = new QComboBox(&root);
    QComboBox* editable = new QComboBox(&root);

    Panel() {
        tool->setFocusPolicy(Qt::StrongFocus);
        editable->setEditable(true);
        cre::app::keepKeysForWidgets(&root);
    }
};

} // namespace

TEST_CASE("Buttons, check boxes, sliders and lists let single-key hotkeys through", "[app][keys]") {
    Panel panel;
    for (QWidget* widget : {static_cast<QWidget*>(panel.tool), static_cast<QWidget*>(panel.push),
                            static_cast<QWidget*>(panel.check), static_cast<QWidget*>(panel.slider),
                            static_cast<QWidget*>(panel.list), static_cast<QWidget*>(panel.choice)}) {
        INFO(widget->metaObject()->className());
        // §8 B, M, W, X, F, 1..9, Shift+D, Page Up/Down on a button: the hotkeys.
        CHECK_FALSE(keeps(widget, Qt::Key_B, Qt::NoModifier, QStringLiteral("b")));
        CHECK_FALSE(keeps(widget, Qt::Key_M, Qt::NoModifier, QStringLiteral("m")));
        CHECK_FALSE(keeps(widget, Qt::Key_W, Qt::NoModifier, QStringLiteral("w")));
        CHECK_FALSE(keeps(widget, Qt::Key_X, Qt::NoModifier, QStringLiteral("x")));
        CHECK_FALSE(keeps(widget, Qt::Key_7, Qt::NoModifier, QStringLiteral("7")));
        CHECK_FALSE(keeps(widget, Qt::Key_D, Qt::ShiftModifier, QStringLiteral("D")));
        // Commands with Ctrl, Alt or Meta always reach the hotkeys.
        CHECK_FALSE(keeps(widget, Qt::Key_S, Qt::ControlModifier));
        CHECK_FALSE(keeps(widget, Qt::Key_Space, Qt::ControlModifier));
        // Tab and Shift+Tab move the focus on (no keyboard trap), even where Tab is a hotkey.
        CHECK(keeps(widget, Qt::Key_Tab));
        CHECK(keeps(widget, Qt::Key_Backtab, Qt::ShiftModifier));
    }
    // Space and Enter press a button; arrows move between buttons.
    for (QWidget* widget : {static_cast<QWidget*>(panel.tool), static_cast<QWidget*>(panel.push),
                            static_cast<QWidget*>(panel.check)}) {
        INFO(widget->metaObject()->className());
        CHECK(keeps(widget, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" ")));
        CHECK(keeps(widget, Qt::Key_Return));
        CHECK_FALSE(keeps(widget, Qt::Key_PageUp)); // §8 level up, which a button does not use
        CHECK_FALSE(keeps(widget, Qt::Key_Delete)); // §8 delete layer
    }
    // A slider moves with arrows, Page Up/Down, Home and End, and is not pressed by Space.
    CHECK(keeps(panel.slider, Qt::Key_Left));
    CHECK(keeps(panel.slider, Qt::Key_PageUp));
    CHECK(keeps(panel.slider, Qt::Key_End));
    CHECK_FALSE(keeps(panel.slider, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" ")));
    // A list: Space toggles the current row, arrows move, F2 renames, Delete removes.
    CHECK(keeps(panel.list, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" ")));
    CHECK(keeps(panel.list, Qt::Key_Down));
    CHECK(keeps(panel.list, Qt::Key_F2));
    CHECK(keeps(panel.list, Qt::Key_Delete));
    // A closed combo box opens with Space or F4 and steps with the arrows.
    CHECK(keeps(panel.choice, Qt::Key_F4));
    CHECK(keeps(panel.choice, Qt::Key_Down));
}

TEST_CASE("Text boxes and spin boxes keep every key they can type", "[app][keys]") {
    Panel panel;
    for (QWidget* widget : {static_cast<QWidget*>(panel.spin), static_cast<QWidget*>(panel.line),
                            static_cast<QWidget*>(panel.editable)}) {
        INFO(widget->metaObject()->className());
        CHECK(keeps(widget, Qt::Key_B, Qt::NoModifier, QStringLiteral("b")));
        CHECK(keeps(widget, Qt::Key_7, Qt::NoModifier, QStringLiteral("7")));
        CHECK(keeps(widget, Qt::Key_D, Qt::ShiftModifier, QStringLiteral("D")));
        CHECK(keeps(widget, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" ")));
        CHECK(keeps(widget, Qt::Key_Delete));
        CHECK(keeps(widget, Qt::Key_PageUp));
        CHECK_FALSE(keeps(widget, Qt::Key_S, Qt::ControlModifier));
    }
}

TEST_CASE("The shared rule answers for widgets the filter is not on", "[app][keys]") {
    QListWidget list;
    QKeyEvent b(QEvent::ShortcutOverride, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    QKeyEvent space(QEvent::ShortcutOverride, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK_FALSE(cre::app::widgetTakesKey(&list, &b));
    CHECK(cre::app::widgetTakesKey(&list, &space));
    CHECK_FALSE(cre::app::widgetTakesKey(nullptr, &space));
}
