#include "app/properties/collapsible_section.h"

#include "app/app_settings.h"

#include <QAccessible>
#include <QAccessibleWidget>
#include <QKeyEvent>
#include <QSettings>
#include <QVBoxLayout>

namespace cumadh::app {
namespace {

// The header as assistive technology sees it: a button that can be expanded, with its state and
// a press action (.claude/rules/accessibility.md: a custom widget needs its own interface).
class SectionHeaderAccessible final : public QAccessibleWidget {
  public:
    explicit SectionHeaderAccessible(SectionHeader* header)
        : QAccessibleWidget(header, QAccessible::Button) {}

    QAccessible::State state() const override {
        QAccessible::State state = QAccessibleWidget::state();
        const auto* header = static_cast<const SectionHeader*>(widget());
        state.expandable = true;
        state.expanded = header->isExpanded();
        state.collapsed = !header->isExpanded();
        return state;
    }

    QStringList actionNames() const override { return {pressAction()}; }

    void doAction(const QString& actionName) override {
        if (actionName == pressAction()) {
            static_cast<SectionHeader*>(widget())->click();
        }
    }
};

QAccessibleInterface* sectionHeaderFactory(const QString& className, QObject* object) {
    if (className == QLatin1String("cumadh::app::SectionHeader") && object->isWidgetType()) {
        return new SectionHeaderAccessible(static_cast<SectionHeader*>(object));
    }
    return nullptr;
}

} // namespace

SectionHeader::SectionHeader(QWidget* parent) : QToolButton(parent) {
    static const bool installed = [] {
        QAccessible::installFactory(&sectionHeaderFactory);
        return true;
    }();
    (void)installed;
    connect(this, &QToolButton::clicked, this, [this] { setExpanded(!m_expanded); });
}

void SectionHeader::setExpanded(bool expanded) {
    if (expanded == m_expanded) {
        return;
    }
    m_expanded = expanded;
    QAccessible::State changed;
    changed.expanded = true;
    changed.collapsed = true;
    QAccessibleStateChangeEvent event(this, changed);
    QAccessible::updateAccessibility(&event);
    emit expandedChanged(expanded);
}

void SectionHeader::keyPressEvent(QKeyEvent* event) {
    // A tool button presses on Space only; a disclosure button toggles on Enter too (WAI-ARIA's
    // disclosure pattern).
    if ((event->key() == Qt::Key_Return || event->key() == Qt::Key_Enter) &&
        event->modifiers() == Qt::NoModifier) {
        click();
        return;
    }
    QToolButton::keyPressEvent(event);
}

QString CollapsibleSection::settingsKey(const QString& id) { return QStringLiteral("properties/") + id; }

CollapsibleSection::CollapsibleSection(const QString& id, const QString& title, QWidget* body,
                                       bool expandedByDefault, QWidget* parent)
    : QWidget(parent), m_id(id), m_body(body) {
    setObjectName(QStringLiteral("section.") + id);
    m_header = new SectionHeader(this);
    m_header->setObjectName(QStringLiteral("section.%1.header").arg(id));
    m_header->setText(title);
    m_header->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_header->setAutoRaise(true);              // flat: a heading, not a pressed button
    m_header->setFocusPolicy(Qt::StrongFocus); // a Tab stop
    m_header->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed); // a heading at the left
    m_header->setAccessibleName(title);
    QFont bold = m_header->font();
    bold.setBold(true);
    m_header->setFont(bold);
    m_header->setExpanded(appSettings().value(settingsKey(id), expandedByDefault).toBool());

    m_body->setParent(this);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(2);
    layout->addWidget(m_header, 0, Qt::AlignLeft);
    layout->addWidget(m_body);

    connect(m_header, &SectionHeader::expandedChanged, this, [this](bool on) {
        sync();
        QSettings settings = appSettings();
        settings.setValue(settingsKey(m_id), on);
        emit expandedChanged(on);
    });
    sync();
}

void CollapsibleSection::sync() {
    const bool expanded = m_header->isExpanded();
    // The state as a glyph and in words, never by colour alone (.claude/rules/accessibility.md).
    m_header->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
    m_header->setAccessibleDescription(expanded ? tr("Expanded") : tr("Collapsed"));
    m_header->setToolTip(expanded ? tr("Hide these settings (Space or Enter)")
                                  : tr("Show these settings (Space or Enter)"));
    m_body->setVisible(expanded);
}

} // namespace cumadh::app
