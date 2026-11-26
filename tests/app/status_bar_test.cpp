// The main window's status bar (src/app/status_bar.h): a message longer than the room left
// of the permanent level indicator is elided with the whole of it in the tooltip, never
// drawn under the indicator (QA 2026-10: "… is now the material's Nor").

#include "app/status_bar.h"

#include <QAccessible>
#include <QCoreApplication>
#include <QFontMetrics>
#include <QLabel>

#include <catch2/catch_test_macros.hpp>

namespace {

void settle() {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
}

} // namespace

TEST_CASE("A long status message is elided before the level indicator, whole in the tooltip",
          "[app][status]") {
    cumadh::app::StatusBar bar;
    auto* level = new QLabel(QStringLiteral("Level 3 of 5"));
    bar.addPermanentWidget(level);
    bar.resize(420, 28);
    bar.show();
    settle();

    const QString longMessage = QStringLiteral(
        "Extracted 3 maps to C:/Users/student/Documents/Cumadh/maps; the normal map is now the material's "
        "Normal channel, shown in lit shading");
    bar.showMessage(longMessage, 10000);
    settle();
    const QRect area = bar.messageArea();
    CHECK(area.right() < level->x()); // the message stops before the indicator
    const QString shown = bar.shownText();
    CHECK(shown != longMessage);
    CHECK(shown.endsWith(QChar(0x2026))); // "…"
    CHECK(bar.fontMetrics().horizontalAdvance(shown) <= area.width());
    CHECK(bar.toolTip() == longMessage);
    CHECK(bar.currentMessage() == longMessage); // the message itself is kept whole
    // Screen readers get the whole message (QA 2026-10: UI Automation saw nothing of it).
    QAccessibleInterface* accessible = QAccessible::queryAccessibleInterface(&bar);
    REQUIRE(accessible != nullptr);
    CHECK(accessible->text(QAccessible::Name) == longMessage);
    CHECK(accessible->text(QAccessible::Description) == longMessage);
    CHECK_FALSE(bar.grab().isNull()); // and drawn

    // A message that fits is shown whole, with no tooltip.
    bar.showMessage(QStringLiteral("Ready"));
    settle();
    CHECK(bar.shownText() == QStringLiteral("Ready"));
    CHECK(bar.toolTip().isEmpty());
    CHECK(accessible->text(QAccessible::Name) == QStringLiteral("Ready"));
    CHECK(accessible->text(QAccessible::Description).isEmpty());
    bar.clearMessage();
    settle();
    CHECK(accessible->text(QAccessible::Name) == QStringLiteral("Status bar"));

    // Widening the bar lets the long message fit again.
    bar.showMessage(longMessage, 10000);
    bar.resize(bar.fontMetrics().horizontalAdvance(longMessage) + level->sizeHint().width() + 80, 28);
    settle();
    CHECK(bar.shownText() == longMessage);
    CHECK(bar.toolTip().isEmpty());
}
