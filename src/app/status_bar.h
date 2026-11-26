#pragma once

// The main window's status bar (MUDBOX_PARITY §1 application shell): QStatusBar, except
// that a message too long for the room left of the permanent widgets (the level indicator)
// is elided at its end ("…") with the whole message in the bar's tooltip, instead of being
// cut off mid-word under the indicator (QA 2026-10: "… is now the material's Nor"). The
// message is drawn, not a child label, so the bar names itself with the whole message for
// screen readers (its accessible name, and its description while elided; QA 2026-10: UI
// Automation saw neither).

#include <QStatusBar>
#include <QString>

class QPaintEvent;
class QResizeEvent;

namespace cumadh::app {

class StatusBar final : public QStatusBar {
    Q_OBJECT

  public:
    explicit StatusBar(QWidget* parent = nullptr);

    // The current message as drawn: whole, or elided to fit messageArea().
    QString shownText() const;
    // Where the message is drawn: from the left edge to just before the leftmost permanent
    // widget (or the size grip), as QStatusBar lays it out.
    QRect messageArea() const;

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    void updateTexts(); // the tooltip and the accessible name and description
};

} // namespace cumadh::app
