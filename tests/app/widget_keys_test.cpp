// Which keys a focused panel control keeps from the window's single-key hotkeys
// (src/app/widget_keys.h; MUDBOX_PARITY §8; QA 2026-10 B1: after a click on a tool tray
// button the first B, W or X was kept by the button and the hotkey never fired).

#include "app/widget_keys.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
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
        cumadh::app::keepKeysForWidgets(&root);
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
        CHECK_FALSE(keeps(widget, Qt::Key_F1)); // the guide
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
        CHECK_FALSE(keeps(widget, Qt::Key_Delete)); // §8 delete layer
    }
    // A slider moves with arrows, Home and End, and is not pressed by Space.
    CHECK(keeps(panel.slider, Qt::Key_Left));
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
        CHECK(keeps(widget, Qt::Key_Home)); // the caret
        CHECK_FALSE(keeps(widget, Qt::Key_S, Qt::ControlModifier));
    }
}

TEST_CASE("Page Up and Page Down step the level from every control but a multi-line text box",
          "[app][keys]") {
    // QA 2026-10: after a click on the Strength slider, Page Down moved the slider 50 -> 40
    // instead of stepping down a level (MUDBOX_PARITY §8: Page Up/Down always step levels).
    Panel panel;
    QPlainTextEdit* notes = new QPlainTextEdit(&panel.root);
    cumadh::app::keepKeysForWidgets(&panel.root);
    for (QWidget* widget : {static_cast<QWidget*>(panel.tool), static_cast<QWidget*>(panel.push),
                            static_cast<QWidget*>(panel.check), static_cast<QWidget*>(panel.slider),
                            static_cast<QWidget*>(panel.spin), static_cast<QWidget*>(panel.line),
                            static_cast<QWidget*>(panel.list), static_cast<QWidget*>(panel.choice),
                            static_cast<QWidget*>(panel.editable)}) {
        INFO(widget->metaObject()->className());
        CHECK_FALSE(keeps(widget, Qt::Key_PageUp));
        CHECK_FALSE(keeps(widget, Qt::Key_PageDown));
    }
    // The spin box's own text field, which has the focus after a click.
    CHECK_FALSE(keeps(panel.spin->findChild<QLineEdit*>(), Qt::Key_PageDown));
    // Sliders, spin boxes and lists keep their arrows for keyboard users.
    CHECK(keeps(panel.slider, Qt::Key_Right));
    CHECK(keeps(panel.spin, Qt::Key_Up));
    CHECK(keeps(panel.list, Qt::Key_Up));
    CHECK(keeps(notes, Qt::Key_PageDown)); // it scrolls the text being typed
}

TEST_CASE("A spin box's selection is cleared when it loses the focus", "[app][keys]") {
    // QA 2026-10: after a click in the viewport (another window: Qt::ActiveWindowFocusReason)
    // the box kept its selection highlight.
    QSpinBox box;
    box.setValue(42);
    auto* edit = box.findChild<QLineEdit*>();
    REQUIRE(edit != nullptr);
    // Qt sends the focus change to the spin box itself, which passes it to its field by a direct
    // call past any filter: that is the event to catch (QA 2026-10 re-check: a filter that
    // looked at the field alone never saw it in the real app).
    const auto loseFocus = [&box, edit](Qt::FocusReason reason) {
        edit->selectAll();
        REQUIRE(edit->hasSelectedText());
        QFocusEvent out(QEvent::FocusOut, reason);
        QCoreApplication::sendEvent(&box, &out);
        return !edit->hasSelectedText();
    };
    QObject application;
    cumadh::app::deselectSpinBoxesOnFocusOut(&application);    // as on qApp
    box.installEventFilter(application.findChild<QObject*>()); // a plain QObject sees no app events
    CHECK(loseFocus(Qt::ActiveWindowFocusReason));
    CHECK(loseFocus(Qt::MouseFocusReason));
    CHECK_FALSE(loseFocus(Qt::PopupFocusReason)); // a context menu: Copy still has the text
}

TEST_CASE("The shared rule answers for widgets the filter is not on", "[app][keys]") {
    QListWidget list;
    QKeyEvent b(QEvent::ShortcutOverride, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    QKeyEvent space(QEvent::ShortcutOverride, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK_FALSE(cumadh::app::widgetTakesKey(&list, &b));
    CHECK(cumadh::app::widgetTakesKey(&list, &space));
    CHECK_FALSE(cumadh::app::widgetTakesKey(nullptr, &space));
}
