#pragma once

// One section of the Properties panel (properties_dock.h): a header button above a body that the
// header shows or hides (docs/design/ui-overhaul.md §2 "progressive disclosure": essentials
// expanded, the rest collapsed and remembered).
//
// The header (SectionHeader) is a disclosure button and a Tab stop: Space or Enter toggles it,
// and so does a click. It shows the section's state as an arrow glyph beside its bold title
// (down: expanded, right: collapsed), never by colour alone; it is not drawn as a pressed or
// accent-filled button (ui-overhaul.md P10: selection, activity and value must not all shout).
// Assistive technology hears the state: the header's accessible interface is a button whose
// state is expandable and expanded or collapsed, announced on each change, with "Expanded" or
// "Collapsed" as its description as well.
//
// Whether each section is expanded is kept in preferences.ini (app_settings.h), under
// "properties/<id>", so it is as the user left it next launch; scripted runs keep it in Qt's test
// location like every remembered choice.

#include <QString>
#include <QToolButton>
#include <QWidget>

namespace cumadh::app {

class SectionHeader final : public QToolButton {
    Q_OBJECT

  public:
    explicit SectionHeader(QWidget* parent);

    bool isExpanded() const { return m_expanded; }
    void setExpanded(bool expanded);

  signals:
    void expandedChanged(bool expanded);

  protected:
    void keyPressEvent(QKeyEvent* event) override;

  private:
    bool m_expanded = false;
};

class CollapsibleSection final : public QWidget {
    Q_OBJECT

  public:
    // `id`: the settings key's last part and the object name's ("section.<id>"); `title` the
    // header's text (translated); `body` the section's controls (reparented); `expandedByDefault`
    // when nothing is remembered.
    CollapsibleSection(const QString& id, const QString& title, QWidget* body, bool expandedByDefault,
                       QWidget* parent);

    QString id() const { return m_id; }
    SectionHeader* header() const { return m_header; }
    QWidget* body() const { return m_body; }
    bool isExpanded() const { return m_header->isExpanded(); }
    // Shows or hides the body and remembers it.
    void setExpanded(bool expanded) { m_header->setExpanded(expanded); }

    static QString settingsKey(const QString& id);

  signals:
    void expandedChanged(bool expanded);

  private:
    void sync();

    QString m_id;
    SectionHeader* m_header = nullptr;
    QWidget* m_body = nullptr;
};

} // namespace cumadh::app
