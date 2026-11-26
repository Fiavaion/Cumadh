#include "app/preferences/preferences_dialog.h"

#include "app/preferences/hotkey_page.h"
#include "app/preferences/navigation_text.h"
#include "app/widget_keys.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QMessageBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {

PreferencesDialog::PreferencesDialog(const input::HotkeyMap& hotkeys, const QList<QAction*>& actions,
                                     const NavigationPreferences& navigation,
                                     std::vector<input::NavigationScheme> schemes,
                                     platform::TabletApi tabletApi, const AutosavePreferences& autosave,
                                     const DisplayPreferences& display, QWidget* parent)
    : QDialog(parent), m_schemes(std::move(schemes)) {
    setWindowTitle(tr("Preferences"));
    resize(720, 560);

    // Interface (§2 navigation).
    auto* interfacePage = new QWidget(this);
    m_scheme = new QComboBox(interfacePage);
    for (const input::NavigationScheme& scheme : m_schemes) {
        m_scheme->addItem(QString::fromStdString(scheme.name), QString::fromStdString(scheme.id));
    }
    m_scheme->setCurrentIndex(std::max(0, m_scheme->findData(navigation.schemeId)));
    m_scheme->setAccessibleName(tr("Navigation scheme"));
    m_scheme->setToolTip(tr("Which mouse buttons and keys tumble, track and dolly the camera"));
    m_schemeSummary = new QLabel(interfacePage);
    m_schemeSummary->setWordWrap(true);
    makeKeyboardReadable(m_schemeSummary);
    // Mnemonics are unique in the dialog: Alt+T is the Tablet tab.
    m_tumbleOnObject = new QCheckBox(tr("T&umble on object"), interfacePage);
    m_tumbleOnObject->setChecked(navigation.tumbleOnObject);
    m_tumbleOnObject->setToolTip(tr("Clicking with the scheme's pivot chord (Maya: Alt+middle click) makes "
                                    "the point under the cursor the "
                                    "centre of tumbling"));
    m_wheelTowardCursor = new QCheckBox(tr("&Wheel zooms toward the cursor"), interfacePage);
    m_wheelTowardCursor->setChecked(navigation.wheelTowardCursor);
    m_wheelTowardCursor->setToolTip(tr("When off, the wheel zooms toward the centre of the view"));

    auto* form = new QFormLayout(interfacePage);
    form->addRow(tr("&Navigation scheme:"), m_scheme);
    form->addRow(QString(), m_schemeSummary);
    form->addRow(QString(), m_tumbleOnObject);
    form->addRow(QString(), m_wheelTowardCursor);
    connect(m_scheme, &QComboBox::currentIndexChanged, this, &PreferencesDialog::schemeChanged);

    // Hotkeys (§8).
    m_hotkeys = new HotkeyPage(hotkeys, actions, this);

    auto* tabs = new QTabWidget(this);
    tabs->addTab(createGeneralPage(autosave, display), tr("&General"));
    tabs->addTab(interfacePage, tr("&Interface"));
    tabs->addTab(m_hotkeys, tr("&Hotkeys"));
    tabs->addTab(createTabletPage(tabletApi), tr("&Tablet"));
    tabs->setAccessibleName(tr("Preference pages"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    connect(buttons, &QDialogButtonBox::accepted, this, &PreferencesDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &PreferencesDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(tabs, 1);
    layout->addWidget(buttons);
    schemeChanged();
}

QWidget* PreferencesDialog::createGeneralPage(const AutosavePreferences& autosave,
                                              const DisplayPreferences& display) {
    // Autosave (PRD M6, ADR-028; a Cumadh extension, Mudbox has none).
    auto* page = new QWidget(this);
    m_autosave = new QCheckBox(tr("Aut&osave a recovery copy of unsaved work"), page);
    m_autosave->setChecked(autosave.enabled);
    m_autosave->setToolTip(
        tr("If Cumadh stops unexpectedly, it offers the copy when it starts again. The copy "
           "never replaces your project file."));
    m_autosaveMinutes = new QSpinBox(page);
    m_autosaveMinutes->setRange(AutosavePreferences::kMinMinutes, AutosavePreferences::kMaxMinutes);
    m_autosaveMinutes->setValue(autosave.minutes);
    //: The unit after the autosave interval's number
    m_autosaveMinutes->setSuffix(tr(" min"));
    m_autosaveMinutes->setAccessibleName(tr("Autosave interval in minutes"));
    m_autosaveMinutes->setToolTip(tr("How often a recovery copy is saved while there are unsaved changes"));
    m_autosaveMinutes->setEnabled(autosave.enabled);
    connect(m_autosave, &QCheckBox::toggled, m_autosaveMinutes, &QWidget::setEnabled);

    // PRD M6 colour theme (colour_theme.h): applied when the dialog is accepted, without a restart.
    m_theme = new QComboBox(page);
    m_theme->addItem(tr("System"), colourThemeId(ColourTheme::System));
    m_theme->addItem(tr("Light"), colourThemeId(ColourTheme::Light));
    m_theme->addItem(tr("Dark"), colourThemeId(ColourTheme::Dark));
    m_theme->setCurrentIndex(std::max(0, m_theme->findData(colourThemeId(display.theme))));
    m_theme->setAccessibleName(tr("Colour theme"));
    m_theme->setToolTip(tr("System follows the light or dark setting of the operating system. The 3D "
                           "viewport keeps its own colours in every theme."));
    // PRD M6 units (length_units.h): how lengths are shown and typed; the scene keeps its numbers.
    m_units = new QComboBox(page);
    for (const LengthUnit unit : kLengthUnits) {
        m_units->addItem(lengthUnitName(unit), lengthUnitId(unit));
    }
    m_units->setCurrentIndex(std::max(0, m_units->findData(lengthUnitId(display.units))));
    m_units->setAccessibleName(tr("Length units"));
    m_units->setToolTip(tr("The unit for lengths such as the clipping planes and the map extraction "
                           "distances. One scene unit is one centimetre, as in exported FBX files."));

    auto* form = new QFormLayout(page);
    form->addRow(QString(), m_autosave);
    form->addRow(tr("Autosave &every:"), m_autosaveMinutes);
    form->addRow(tr("&Colour theme:"), m_theme);
    form->addRow(tr("Length &units:"), m_units);
    return page;
}

QWidget* PreferencesDialog::createTabletPage(platform::TabletApi tabletApi) {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    auto* note = new QLabel(page);
    note->setWordWrap(true);
    makeKeyboardReadable(note);
    if (!platform::tabletApiSelectable()) {
        note->setText(tr("Cumadh reads pen pressure and tilt through the system's own tablet support "
                         "(macOS: the system pen events, including Apple Pencil through Sidecar; "
                         "Linux: XInput2 or the Wayland tablet protocol). There is nothing to choose."));
    } else {
        m_tabletApi = new QComboBox(page);
        m_tabletApi->addItem(
            tr("Windows Ink (recommended)"),
            QString::fromUtf8(platform::tabletApiId(platform::TabletApi::WindowsInk).data()));
        m_tabletApi->addItem(tr("Wintab (older Wacom-compatible drivers)"),
                             QString::fromUtf8(platform::tabletApiId(platform::TabletApi::Wintab).data()));
        m_tabletApi->setCurrentIndex(tabletApi == platform::TabletApi::Wintab ? 1 : 0);
        m_tabletApi->setAccessibleName(tr("Tablet API"));
        m_tabletApi->setToolTip(tr("How Windows passes pen pressure and tilt to Cumadh"));
        note->setText(tr("Use Wintab only if pressure does not work with Windows Ink; it needs the tablet "
                         "maker's driver."));
        auto* form = new QFormLayout;
        form->addRow(tr("Tablet &API:"), m_tabletApi);
        layout->addLayout(form);
    }
    layout->addWidget(note);
    layout->addStretch();
    return page;
}

void PreferencesDialog::schemeChanged() {
    // The id is a named local: binding the returned reference in an expression that
    // also creates a temporary argument trips gcc's -Wdangling-reference.
    const QString id = m_scheme->currentData().toString();
    const input::NavigationScheme& scheme = schemeById(m_schemes, id);
    QStringList lines;
    for (const input::NavBinding& binding : scheme.bindings) {
        lines << tr("%1: %2").arg(describeNavAction(binding.action), describeNavInput(binding));
    }
    m_schemeSummary->setText(lines.join(QLatin1Char('\n')));
    m_hotkeys->setNavigationScheme(scheme);
}

input::HotkeyMap PreferencesDialog::hotkeys() const { return m_hotkeys->map(); }

NavigationPreferences PreferencesDialog::navigation() const {
    NavigationPreferences preferences;
    preferences.schemeId = m_scheme->currentData().toString();
    preferences.tumbleOnObject = m_tumbleOnObject->isChecked();
    preferences.wheelTowardCursor = m_wheelTowardCursor->isChecked();
    return preferences;
}

platform::TabletApi PreferencesDialog::tabletApi() const {
    if (m_tabletApi == nullptr) {
        return platform::TabletApi::SystemDefault;
    }
    return platform::tabletApiFromId(m_tabletApi->currentData().toString().toStdString());
}

AutosavePreferences PreferencesDialog::autosave() const {
    AutosavePreferences preferences;
    preferences.enabled = m_autosave->isChecked();
    preferences.minutes = m_autosaveMinutes->value();
    return preferences;
}

DisplayPreferences PreferencesDialog::display() const {
    DisplayPreferences preferences;
    preferences.theme = colourThemeFromId(m_theme->currentData().toString());
    preferences.units = lengthUnitFromId(m_units->currentData().toString());
    return preferences;
}

void PreferencesDialog::accept() {
    if (m_hotkeys->hasConflicts()) {
        QMessageBox::warning(
            this, tr("Preferences"),
            tr("Some shortcuts are used by more than one command, so none of them would work. "
               "Change or clear them on the Hotkeys page first."));
        return;
    }
    QDialog::accept();
}

} // namespace cumadh::app
