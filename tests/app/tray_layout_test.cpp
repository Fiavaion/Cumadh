// The Sculpt Tools tray's grid (src/app/tray_layout.h; QA 2026-10: its fixed five columns kept
// a half-screen window from having a viewport): five columns when wide, three when narrow,
// the height following the width, the buttons in the order added.

#include "app/tray_layout.h"

#include <QDockWidget>
#include <QToolButton>
#include <QWidget>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

TEST_CASE("The tray reflows from five columns to three as it narrows", "[app][layout]") {
    QWidget tray;
    auto* layout = new cumadh::app::TrayLayout(&tray, 3, 5);
    std::vector<QToolButton*> buttons;
    for (int i = 0; i < 18; ++i) { // the 18 sculpt brushes
        auto* button = new QToolButton(&tray);
        button->setText(QStringLiteral("Contrast"));
        layout->addWidget(button);
        buttons.push_back(button);
    }
    const QSize wide = layout->sizeHint();
    const QSize least = layout->minimumSize();
    REQUIRE(least.width() < wide.width());
    CHECK(layout->columnsFor(wide.width()) == 5);
    CHECK(layout->columnsFor(least.width()) == 3);
    CHECK(layout->columnsFor(least.width() / 2) == 3); // never fewer
    CHECK(layout->columnsFor(wide.width() * 2) == 5);  // never more
    // Four rows at five columns, six at three: the narrow tray is taller.
    CHECK(layout->heightForWidth(least.width()) > layout->heightForWidth(wide.width()));
    CHECK(least.height() == wide.height()); // before it is laid out: the most columns' rows

    // Laid out narrow, the buttons go row by row in the order added (the Tab order).
    tray.resize(least.width(), layout->heightForWidth(least.width()));
    layout->setGeometry(tray.rect());
    CHECK(buttons[1]->x() > buttons[0]->x());
    CHECK(buttons[3]->x() == buttons[0]->x()); // the fourth starts the second row
    CHECK(buttons[3]->y() > buttons[0]->y());
    CHECK(buttons[17]->geometry().bottom() <= tray.height());
    CHECK(buttons[2]->geometry().right() <= tray.width());
    // Laid out narrow, its least height is the six rows', so a short panel cannot clip them.
    CHECK(layout->minimumSize().height() == layout->heightForWidth(least.width()));
    layout->setGeometry(QRect(0, 0, wide.width(), wide.height()));
    CHECK(layout->minimumSize().height() == wide.height());
}

TEST_CASE("The tray balances its rows and asks for no more width than it prefers", "[app][layout]") {
    QWidget tray;
    auto* layout = new cumadh::app::TrayLayout(&tray, 3, 18, 9);
    for (int i = 0; i < 18; ++i) {
        auto* button = new QToolButton(&tray);
        button->setText(QStringLiteral("Contrast"));
        layout->addWidget(button);
    }
    layout->setSpacing(0);
    layout->setContentsMargins(0, 0, 0, 0);
    const int cell = layout->sizeHint().width() / 9;
    // The size hint is nine columns wide, not eighteen.
    CHECK(layout->sizeHint().width() == 9 * cell);
    CHECK(layout->heightForWidth(9 * cell) == layout->sizeHint().height());
    // Room for seventeen or twelve: nine and nine, not seventeen and one.
    CHECK(layout->columnsFor(17 * cell) == 9);
    CHECK(layout->columnsFor(12 * cell) == 9);
    // Room for eighteen: one row. Room for eight: three rows of six.
    CHECK(layout->columnsFor(18 * cell) == 18);
    CHECK(layout->columnsFor(8 * cell) == 6);
}

TEST_CASE("The tray never stretches its cells across a wide row", "[app][layout]") {
    QWidget paint;
    auto* tray = new cumadh::app::TrayLayout(&paint, 3, 7);
    std::vector<QToolButton*> buttons;
    for (int i = 0; i < 7; ++i) {
        auto* button = new QToolButton(&paint);
        button->setText(QStringLiteral("Paint Brush"));
        button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed); // as a ToolTile
        tray->addWidget(button);
        buttons.push_back(button);
    }
    const int cell = tray->cell().width();
    // Laid out far wider than its cells need: the cells keep their width, from the left.
    tray->setGeometry(QRect(0, 0, 40 * cell, 200));
    CHECK(buttons[0]->width() == cell);
    CHECK(buttons[0]->x() == tray->contentsMargins().left());
    CHECK(buttons[1]->x() == buttons[0]->geometry().right() + 1 + std::max(0, tray->spacing()));
}

TEST_CASE("A tray behind another tab asks for one row's height only", "[app][layout]") {
    QDockWidget dock;
    auto* tray = new QWidget;
    auto* layout = new cumadh::app::TrayLayout(tray, 3, 18);
    for (int i = 0; i < 18; ++i) {
        auto* button = new QToolButton(tray);
        button->setText(QStringLiteral("Contrast"));
        layout->addWidget(button);
    }
    dock.setWidget(tray);
    layout->followDock(&dock); // the dock is not shown: not in view
    const int oneRow = layout->heightForWidth(100 * layout->cell().width());
    const int narrow = layout->minimumSize().width();
    layout->setGeometry(QRect(0, 0, narrow, layout->heightForWidth(narrow))); // a narrow place passed through
    CHECK(layout->minimumSize().height() == oneRow);
    dock.show(); // in view: the rows at the columns laid out
    layout->setGeometry(QRect(0, 0, narrow, layout->heightForWidth(narrow)));
    CHECK(layout->minimumSize().height() == layout->heightForWidth(narrow));
    CHECK(layout->minimumSize().height() > oneRow);
}
