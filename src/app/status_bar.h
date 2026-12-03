#pragma once

// The main window's status bar (MUDBOX_PARITY §1 application shell): QStatusBar, except
// that a message too long for the room left of the permanent widgets (the level indicator)
// is elided at its end ("…") with the whole message in the bar's tooltip, instead of being
// cut off mid-word under the indicator (QA 2026-10: "… is now the material's Nor"). The
// message is drawn, not a child label, so the bar names itself with the whole message for
// screen readers (its accessible name, and its description while elided; QA 2026-10: UI
// Automation saw neither).

#include <QLabel>
#include <QStatusBar>
#include <QString>
#include <QStringList>

class QPaintEvent;
class QResizeEvent;

namespace cumadh::app {

// The tool line (UI overhaul S6): the active tool, stamp, stencil and mirror mode as one line of
// words, a permanent widget of the status bar left of the object text. It takes at most two
// fifths of the bar. When that is too little, whole parts are dropped (the stencil first, then
// the stamp, then the mirror) and last the tool is elided at its end, so the object text and the
// messages keep their room. The whole line is always in the tooltip and the accessible name and
// description (words, never colour).
class ToolSummary final : public QLabel {
    Q_OBJECT

  public:
    explicit ToolSummary(QWidget* parent = nullptr);

    // The parts, in reading order: tool, stamp, stencil, mirror. Empty parts are left out.
    void setParts(const QStringList& parts);
    // The whole line, and what is drawn of it now.
    QString fullText() const { return join(m_parts); }
    QString shownText() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

  protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

  private:
    static QString separator() { return QStringLiteral(" · "); } // middle dot
    static QString join(const QStringList& parts);               // the parts that are not empty
    int availableWidth() const;

    QStringList m_parts;
};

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
