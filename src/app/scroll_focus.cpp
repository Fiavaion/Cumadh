#include "app/scroll_focus.h"

#include <QApplication>
#include <QScrollArea>

namespace cumadh::app {

void keepFocusInView(QScrollArea* area) {
    // The connection goes with the area (its context object).
    QObject::connect(qApp, &QApplication::focusChanged, area, [area](QWidget*, QWidget* now) {
        QWidget* contents = area->widget();
        if (now == nullptr || contents == nullptr || !contents->isAncestorOf(now)) {
            return;
        }
        // The whole widget, not ensureWidgetVisible's text cursor (a spin box would show
        // only its caret), with a small margin when it fits.
        constexpr int kMargin = 4;
        const QRect rect(now->mapTo(contents, QPoint(0, 0)), now->size());
        area->ensureVisible(rect.center().x(), rect.center().y(), rect.width() / 2 + kMargin,
                            rect.height() / 2 + kMargin);
    });
}

QScrollArea* scrollingPanel(QWidget* contents) {
    auto* area = new QScrollArea;
    area->setWidget(contents);
    area->setWidgetResizable(true);
    area->setFrameShape(QFrame::NoFrame);
    area->setFocusPolicy(Qt::NoFocus); // Tab goes to the controls inside
    keepFocusInView(area);
    return area;
}

} // namespace cumadh::app
