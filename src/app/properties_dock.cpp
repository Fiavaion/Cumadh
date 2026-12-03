#include "app/properties_dock.h"

#include "app/paint_controller.h"
#include "app/properties/brush_section.h"
#include "app/properties/collapsible_section.h"
#include "app/properties/falloff_section.h"
#include "app/properties/stamp_section.h"
#include "app/properties/stencil_section.h"
#include "app/properties/stroke_section.h"
#include "app/scroll_focus.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QAbstractButton>
#include <QKeySequence>
#include <QLabel>
#include <QPointer>
#include <QScrollArea>
#include <QShortcut>
#include <QToolButton>
#include <QVBoxLayout>

namespace cumadh::app {

PropertiesDock::PropertiesDock(const Sources& sources, QWidget* parent)
    : QDockWidget(tr("Properties"), parent), m_strokes(sources.strokes), m_paint(sources.paint) {
    setObjectName(QStringLiteral("dock.properties"));
    auto* contents = new QWidget;

    m_brush =
        new BrushSection(sources.strokes, sources.paint, sources.presets, sources.setUpChannel, contents);
    m_stamp = new StampSection(sources.strokes, sources.stamps, contents);
    m_stencil = new StencilSection(sources.stencil, sources.stencils, sources.showStencil,
                                   sources.transformStencil, contents);
    m_falloff = new FalloffSection(sources.strokes, contents);
    m_stroke = new StrokeSection(sources.strokes, contents);

    // Essentials expanded, the rest collapsed, until the user changes them (ui-overhaul.md §2.6).
    struct Entry {
        Section section;
        const char* id;
        QString title;
        QWidget* body;
        bool expanded;
    };
    const Entry entries[kSectionCount] = {
        {Section::Brush, "brush", tr("Brush"), m_brush, true},
        {Section::Stamp, "stamp", tr("Stamp"), m_stamp, true},
        {Section::Stencil, "stencil", tr("Stencil"), m_stencil, false},
        {Section::Falloff, "falloff", tr("Falloff"), m_falloff, true},
        {Section::Stroke, "stroke", tr("Stroke"), m_stroke, false},
        {Section::Mirror, "mirror", tr("Mirror"), sources.mirror, false},
    };
    auto* layout = new QVBoxLayout(contents);
    for (const Entry& entry : entries) {
        auto* section = new CollapsibleSection(QString::fromLatin1(entry.id), entry.title, entry.body,
                                               entry.expanded, contents);
        m_sections[static_cast<int>(entry.section)] = section;
        layout->addWidget(section);
    }
    layout->addStretch();
    // Tab order: each header, then its section's controls, section by section (the bodies were
    // made before their headers, and the Mirror controls elsewhere).
    QList<QWidget*> order;
    for (CollapsibleSection* section : m_sections) {
        order << section->header();
        QWidget* body = section->body();
        for (QWidget* w = body->nextInFocusChain(); w != body; w = w->nextInFocusChain()) {
            // Not a spin box's or combo box's own line edit: the box stands for it.
            const bool proxy = w->parentWidget() != nullptr && w->parentWidget()->focusProxy() == w;
            if (body->isAncestorOf(w) && (w->focusPolicy() & Qt::TabFocus) && !proxy) {
                order << w;
            }
        }
    }
    for (qsizetype i = 1; i < order.size(); ++i) {
        QWidget::setTabOrder(order[i - 1], order[i]);
    }
    keepMnemonicsWhenCollapsed();

    // One vertical scroll area: a short window scrolls the sections, never clips them.
    m_scroll = scrollingPanel(contents);
    m_scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    setWidget(m_scroll);

    connect(m_stamp, &StampSection::chooseRequested, this, &PropertiesDock::chooseStampRequested);
    connect(m_stencil, &StencilSection::chooseRequested, this, &PropertiesDock::chooseStencilRequested);
    connect(m_brush, &BrushSection::choosePresetRequested, this, &PropertiesDock::choosePresetRequested);
    connect(m_strokes, &StrokeController::brushChanged, this, &PropertiesDock::updateTitle);
    connect(m_paint, &PaintController::brushChanged, this, &PropertiesDock::updateTitle);
    connect(m_paint, &PaintController::modeChanged, this, &PropertiesDock::updateTitle);
    updateTitle();
    keepKeysForWidgets(contents);
}

void PropertiesDock::keepMnemonicsWhenCollapsed() {
    // A collapsed section's controls are hidden, and Qt ignores the Alt letters of hidden labels
    // and buttons. While it is collapsed, a shortcut on its (visible) header stands in for each
    // of them: it expands the section and focuses the control, as the letter would if it showed.
    for (CollapsibleSection* section : m_sections) {
        QList<std::pair<QKeySequence, QWidget*>> letters;
        for (QLabel* label : section->body()->findChildren<QLabel*>()) {
            if (label->buddy() != nullptr) {
                letters.append({QKeySequence::mnemonic(label->text()), label->buddy()});
            }
        }
        for (QAbstractButton* button : section->body()->findChildren<QAbstractButton*>()) {
            letters.append({QKeySequence::mnemonic(button->text()), button});
        }
        for (const auto& [key, target] : letters) {
            if (key.isEmpty()) {
                continue;
            }
            auto* shortcut = new QShortcut(key, section->header()); // window-wide, as a label's own
            shortcut->setEnabled(!section->isExpanded());
            connect(section, &CollapsibleSection::expandedChanged, shortcut,
                    [shortcut](bool expanded) { shortcut->setEnabled(!expanded); });
            connect(shortcut, &QShortcut::activated, this,
                    [this, section, target = QPointer<QWidget>(target)] {
                        section->setExpanded(true);
                        if (target != nullptr && target->isVisibleTo(section) && target->isEnabled()) {
                            target->setFocus(Qt::ShortcutFocusReason);
                            m_scroll->ensureWidgetVisible(target);
                        } else {
                            section->header()->setFocus(
                                Qt::ShortcutFocusReason); // its row is not shown in this mode
                        }
                    });
        }
    }
}

void PropertiesDock::updateTitle() {
    // Says whose settings these are (Nielsen's "visibility of system status").
    setWindowTitle(m_paint->paintMode()
                       //: %1 the paint brush's name, such as "Airbrush"
                       ? tr("Properties: Paint brush (%1)").arg(paintBrushTitle(m_paint->brush()))
                       //: %1 the sculpt brush's name, such as "Wax"
                       : tr("Properties: Sculpt brush (%1)").arg(brushName(m_strokes->brush())));
}

void PropertiesDock::focusSection(Section which) {
    CollapsibleSection* section = this->section(which);
    section->setExpanded(true);
    // The first Tab stop of the section's body, in focus order.
    QWidget* body = section->body();
    for (QWidget* w = body->nextInFocusChain(); w != body; w = w->nextInFocusChain()) {
        if (body->isAncestorOf(w) && (w->focusPolicy() & Qt::TabFocus) && w->isVisibleTo(body) &&
            w->isEnabled()) {
            w->setFocus(Qt::ShortcutFocusReason);
            m_scroll->ensureWidgetVisible(section->header());
            return;
        }
    }
    section->header()->setFocus(Qt::ShortcutFocusReason);
}

} // namespace cumadh::app
