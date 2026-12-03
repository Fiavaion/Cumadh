#include "app/smoke_ui_checks.h"

#include "app/check_box_checks.h"
#include "app/colour_contrast.h"
#include "app/colour_theme.h"
#include "app/curve_editor_checks.h"
#include "app/dialog_fit_checks.h"
#include "app/dock_checks.h"
#include "app/hotkey_focus_checks.h"
#include "app/hotkeys.h"
#include "app/item_delegate.h"
#include "app/layout_checks.h"
#include "app/main_window.h"
#include "app/painting_layout_checks.h"
#include "app/panel_checks.h"
#include "app/preferences/hotkey_page.h"
#include "app/preferences/preferences_dialog.h"
#include "app/preferences/shortcut_capture_dialog.h"
#include "app/shell_layout_checks.h"
#include "app/status_checks.h"
#include "app/symmetry_controller.h"
#include "app/widget_keys.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QCursor>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFontMetrics>
#include <QGroupBox>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMap>
#include <QMenu>
#include <QMenuBar>
#include <QPainter>
#include <QPalette>
#include <QPixmap>
#include <QScreen>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleOption>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>
#include <QTemporaryDir>

#include <algorithm>
#include <utility>
#include <vector>

namespace cumadh::app {
namespace {

struct Mnemonic {
    QChar letter;
    QString text;
    QMap<const QStackedWidget*, int> pages; // the page of each stack the widget is on
};

// The Alt+letter of `text` ("F&ield" -> 'i'), or a null QChar. "&&" is a literal '&'.
QChar mnemonicOf(const QString& text) {
    for (qsizetype i = 0; i + 1 < text.size(); ++i) {
        if (text[i] != QLatin1Char('&')) {
            continue;
        }
        if (text[i + 1] == QLatin1Char('&')) {
            ++i;
            continue;
        }
        return text[i + 1].toLower();
    }
    return {};
}

QMap<const QStackedWidget*, int> pagesOf(const QWidget* widget) {
    QMap<const QStackedWidget*, int> pages;
    for (const QWidget* child = widget; child != nullptr; child = child->parentWidget()) {
        if (const auto* stack = qobject_cast<const QStackedWidget*>(child->parentWidget())) {
            pages.insert(stack, stack->indexOf(const_cast<QWidget*>(child)));
        }
    }
    return pages;
}

// True if the two can be on screen together: no stack shows one page for each.
bool canShowTogether(const Mnemonic& a, const Mnemonic& b) {
    for (auto it = a.pages.cbegin(); it != a.pages.cend(); ++it) {
        if (b.pages.contains(it.key()) && b.pages.value(it.key()) != it.value()) {
            return false;
        }
    }
    return true;
}

QString withoutAmpersands(QString text) {
    text.replace(QStringLiteral("&&"), QStringLiteral("\x01"));
    text.remove(QLatin1Char('&'));
    text.replace(QStringLiteral("\x01"), QStringLiteral("&"));
    return text;
}

void sendKey(QWidget* target, int key, Qt::KeyboardModifiers modifiers) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QCoreApplication::sendEvent(target, &press);
}

// The prompt must refuse plain Tab and Shift+Tab (they move focus) and say so, and
// still record other chords, including Ctrl+Tab.
void checkShortcutPrompt(QWidget* parent, QStringList& failures) {
    const std::pair<int, Qt::KeyboardModifiers> refused[] = {{Qt::Key_Tab, Qt::NoModifier},
                                                             {Qt::Key_Backtab, Qt::ShiftModifier}};
    for (const auto& [key, modifiers] : refused) {
        ShortcutCaptureDialog prompt(parent, QStringLiteral("Test"));
        sendKey(&prompt, key, modifiers);
        if (!prompt.recorded().isEmpty() || prompt.result() == QDialog::Accepted) {
            failures << QStringLiteral("the shortcut prompt recorded %1")
                            .arg(prompt.recorded().toString(QKeySequence::PortableText));
        } else if (!prompt.tabRefusalShown()) {
            failures << QStringLiteral("the shortcut prompt refused Tab without saying why");
        }
    }
    ShortcutCaptureDialog prompt(parent, QStringLiteral("Test"));
    sendKey(&prompt, Qt::Key_Tab, Qt::ControlModifier);
    if (prompt.recorded() != QKeySequence(QStringLiteral("Ctrl+Tab"))) {
        failures << QStringLiteral("the shortcut prompt did not record Ctrl+Tab");
    }
}

// Every label that takes keyboard focus, or is meant to be read with the keyboard, must
// be a Tab stop and show focus (a frame), not only a caret.
void checkFocusFrames(QWidget* root, const QString& where, QStringList& failures) {
    for (const QLabel* label : root->findChildren<QLabel*>()) {
        const bool keyboardReadable = (label->focusPolicy() & Qt::TabFocus) ||
                                      (label->textInteractionFlags() & Qt::TextSelectableByKeyboard);
        if (keyboardReadable && (!hasFocusFrame(label) || !(label->focusPolicy() & Qt::TabFocus))) {
            failures << QStringLiteral("%1: the focusable label '%2' has no focus frame")
                            .arg(where, label->accessibleName().isEmpty() ? label->text().left(40)
                                                                          : label->accessibleName());
        }
    }
}

// Saved hotkeys that bind one key twice are repaired on load: the first command keeps it.
void checkHotkeyLoadConflicts(MainWindow* window, QStringList& failures) {
    HotkeyManager* hotkeys = window->hotkeys();
    const input::HotkeyMap before = hotkeys->map();
    const QString path = HotkeyManager::filePath(); // Qt's test location in smoke runs
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        failures << QStringLiteral("could not write %1").arg(path);
        return;
    }
    // view.frameAll (A) is registered before view.wireframe; Ctrl+pgup is PgUp in
    // another spelling, so those two conflict as well.
    file.write(R"({"format": "cumadh-hotkeys", "version": 1, "hotkeys": {
        "view.wireframe": "a", "view.grid": "Ctrl+PgUp", "view.groundPlane": "Ctrl+pgup"}})");
    file.close();
    QString error;
    const bool loaded = hotkeys->load(&error);
    const input::HotkeyMap& map = hotkeys->map();
    if (!loaded) {
        failures << QStringLiteral("hotkeys with a conflict did not load: %1").arg(error);
    } else if (map.shortcut("view.frameAll") != "A" || !map.shortcut("view.wireframe").empty() ||
               map.shortcut("view.grid") != "Ctrl+PgUp" || !map.shortcut("view.groundPlane").empty() ||
               !map.conflicts().empty()) {
        failures << QStringLiteral("loading conflicting hotkeys did not keep the first binding and clear the "
                                   "later one");
    } else if (hotkeys->action(QStringLiteral("view.wireframe"))->shortcut() != QKeySequence()) {
        failures << QStringLiteral("the cleared shortcut is still on the Wireframe action");
    }
    QFile::remove(path);
    hotkeys->setMap(before);
}

// Preferences > Hotkeys > Import says what it did (QA 2026-10: no confirmation): how many
// shortcuts changed, the commands skipped, and that a second import changed nothing.
void checkHotkeyImport(MainWindow* window, QStringList& failures) {
    QTemporaryDir folder;
    const QString path = folder.filePath(QStringLiteral("imported-hotkeys.json"));
    QFile file(path);
    if (!folder.isValid() || !file.open(QIODevice::WriteOnly)) {
        failures << QStringLiteral("could not write %1").arg(path);
        return;
    }
    const input::HotkeyMap& current = window->hotkeys()->map();
    file.write(QStringLiteral(R"({"format": "cumadh-hotkeys", "version": 1, "hotkeys": {
        "view.wireframe": "Ctrl+Alt+F11", "view.grid": "Ctrl+Alt+F12", "view.frameAll": "%1",
        "no.such.command": "X"}})")
                   .arg(QString::fromStdString(current.shortcut("view.frameAll")))
                   .toUtf8());
    file.close();
    HotkeyPage page(current, window->hotkeys()->actions(), window);
    QString report;
    if (!page.importFrom(path, report) || !report.contains(QStringLiteral("2 shortcut")) ||
        !report.contains(QStringLiteral("1 command")) ||
        !report.contains(QStringLiteral("imported-hotkeys.json")) ||
        page.map().shortcut("view.wireframe") != "Ctrl+Alt+F11") {
        failures << QStringLiteral("Import Hotkeys did not confirm the import: '%1'").arg(report);
    }
    if (!page.importFrom(path, report) || report.contains(QStringLiteral("2 shortcut")) ||
        !report.contains(QStringLiteral("already matched"))) {
        failures << QStringLiteral("a second Import Hotkeys did not say nothing changed: '%1'").arg(report);
    }
    if (page.importFrom(folder.filePath(QStringLiteral("missing.json")), report) || report.isEmpty()) {
        failures << QStringLiteral("Import Hotkeys of a missing file did not say why");
    }
    // Export says so too, naming the file (QA 2026-10: it said nothing).
    const QString exported = folder.filePath(QStringLiteral("exported-hotkeys.json"));
    if (!page.exportTo(exported, report) || !QFile::exists(exported) ||
        !report.contains(QStringLiteral("exported-hotkeys.json"))) {
        failures << QStringLiteral("Export Hotkeys did not confirm the export: '%1'").arg(report);
    }
    if (page.exportTo(folder.path(), report) || report.isEmpty()) { // a folder, not a file: cannot write
        failures << QStringLiteral("Export Hotkeys that could not write did not say why");
    }
}
// What marks the selected row, measured against an unselected row: the accent bar at its start
// (WCAG 3:1 for a UI indicator, UI overhaul P10: the row's fill is a calm tint) and the
// command's text on the tint (4.5:1).
struct SelectionContrast {
    QRgb bar = 0;
    QRgb fill = 0;
    QRgb plain = 0;
    QRgb text = 0;
    double fillRatio = 1.0;
    double textRatio = 1.0;
};

constexpr double kIndicatorRatio = 3.0;
constexpr double kTextRatio = 4.5;

SelectionContrast sampleSelection(QTableWidget* table, int selectedRow, int plainRow,
                                  const QString& savePath) {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
    const QPixmap pixmap = table->viewport()->grab();
    const QImage image = pixmap.toImage();
    if (!savePath.isEmpty()) {
        image.save(savePath);
    }
    const double scale = pixmap.devicePixelRatio();
    const auto scaled = [scale](int value) { return static_cast<int>(value * scale); };
    const QRect selectedCell = table->visualRect(table->model()->index(selectedRow, 0));
    const QRect plainCell = table->visualRect(table->model()->index(plainRow, 0));
    // Past the end of the command's text, so the fill, not the letters, is sampled.
    const auto fillOf = [&](const QRect& cell) {
        return image.pixel(scaled(cell.right() - 8), scaled(cell.center().y()));
    };
    SelectionContrast result;
    result.fill = fillOf(selectedCell);
    result.plain = fillOf(plainCell);
    result.bar = image.pixel(scaled(selectedCell.left() + 1), scaled(selectedCell.center().y()));
    result.fillRatio =
        contrastRatio(QColor(result.bar),
                      QColor(image.pixel(scaled(plainCell.left() + 1), scaled(plainCell.center().y()))));
    // The text colour is the pixel inside the letters that differs most from the fill
    // (antialiased edges are in between). The band is inset from the cell's edges so a
    // focus frame is not taken for text.
    const QString text = table->item(selectedRow, 0)->text();
    const QFontMetrics metrics = table->fontMetrics();
    const int textRight =
        std::min(selectedCell.right() - 4, selectedCell.left() + 4 + metrics.horizontalAdvance(text));
    const int halfBand = std::max(1, metrics.ascent() / 3);
    for (int y = scaled(selectedCell.center().y() - halfBand);
         y <= scaled(selectedCell.center().y() + halfBand); ++y) {
        for (int x = scaled(selectedCell.left() + 4); x < scaled(textRight); ++x) {
            const QRgb pixel = image.pixel(x, y);
            const double ratio = contrastRatio(QColor(pixel), QColor(result.fill));
            if (ratio > result.textRatio) {
                result.textRatio = ratio;
                result.text = pixel;
            }
        }
    }
    return result;
}

QString describe(const SelectionContrast& c) {
    return QStringLiteral("bar %1 on the plain row = %3:1, tint %2, text %4 on the tint = %5:1")
        .arg(QColor(c.bar).name(), QColor(c.fill).name())
        .arg(c.fillRatio, 0, 'f', 2)
        .arg(QColor(c.text).name())
        .arg(c.textRatio, 0, 'f', 2);
}

// The hotkey table's selection in the current style and colour scheme, with the table
// focused and after Tab has moved focus on (to the buttons the selection applies to).
// Returns a note; adds a failure when the fill is below 3:1 or the text below 4.5:1.
QString measureSelection(PreferencesDialog& dialog, const QString& outputDirectory, const QString& scheme,
                         QStringList& failures) {
    auto* tabs = dialog.findChild<QTabWidget*>();
    auto* table = dialog.findChild<QTableWidget*>();
    if (tabs == nullptr || table == nullptr || table->rowCount() < 5) {
        failures << QStringLiteral("the Preferences dialog has no hotkey table");
        return {};
    }
    for (int i = 0; i < tabs->count(); ++i) {
        if (tabs->widget(i)->isAncestorOf(table)) {
            tabs->setCurrentIndex(i); // the Hotkeys page
        }
    }
    dialog.show();
    dialog.activateWindow();
    table->setFocus();
    table->setCurrentCell(1, 0);
    const QDir output(outputDirectory);
    const auto savePath = [&](const QString& state) {
        return outputDirectory.isEmpty()
                   ? QString()
                   : output.filePath(QStringLiteral("hotkey_selection_%1_%2.png").arg(scheme, state));
    };
    // The unselected row to compare with must not be under the real mouse pointer,
    // which would give it the hover fill.
    const int pointerRow = table->rowAt(table->viewport()->mapFromGlobal(QCursor::pos()).y());
    const int plainRow = pointerRow == 3 ? 4 : 3;
    const SelectionContrast focused =
        sampleSelection(table, 1, plainRow, savePath(QStringLiteral("focused")));
    table->nextInFocusChain()->setFocus(Qt::TabFocusReason);
    const SelectionContrast unfocused =
        sampleSelection(table, 1, plainRow, savePath(QStringLiteral("unfocused")));
    dialog.hide();
    const QString note =
        QStringLiteral("hotkey selection (%1, %2): focused %3; unfocused %4")
            .arg(QApplication::style()->name(), scheme, describe(focused), describe(unfocused));
    for (const SelectionContrast* state : {&focused, &unfocused}) {
        if (state->fillRatio < kIndicatorRatio || state->textRatio < kTextRatio) {
            failures << QStringLiteral("%1: the selection needs a 3:1 bar and 4.5:1 text").arg(note);
            break;
        }
    }
    return note;
}

// The colour theme preference (PRD M6, colour_theme.h) in the real window: Light and Dark
// applied as Preferences applies them, each checked on the application's actual palette
// (text 4.5:1 on window, base and button), the hotkey table's selection measured, the plain
// check box's indicator checked, and the main window saved as main_window_<theme>.png with an
// output folder (a screen grab, so the viewport shows too). The two themes' windows must
// differ in lightness the right way round. Then the theme goes back to System. Where the
// platform cannot switch, Cumadh's own palette stands in and the note says so.
void checkBothThemes(MainWindow* window, PreferencesDialog& dialog, const QString& outputDirectory,
                     QStringList& notes, QStringList& failures) {
    const std::pair<ColourTheme, QString> themes[] = {{ColourTheme::Light, QStringLiteral("light")},
                                                      {ColourTheme::Dark, QStringLiteral("dark")}};
    double windowLuminance[2] = {0.0, 0.0};
    for (int index = 0; index < 2; ++index) {
        const auto& [theme, name] = themes[index];
        applyColourTheme(theme);
        for (int i = 0; i < 10; ++i) {
            QCoreApplication::processEvents();
        }
        const QString inEffect = colourThemeFallbackActive() ? name + QStringLiteral("-fallback") : name;
        const QPalette palette = QApplication::palette();
        windowLuminance[index] = relativeLuminance(palette.color(QPalette::Window));
        const std::pair<QPalette::ColorRole, QPalette::ColorRole> pairs[] = {
            {QPalette::WindowText, QPalette::Window},
            {QPalette::Text, QPalette::Base},
            {QPalette::ButtonText, QPalette::Button},
            {QPalette::HighlightedText, QPalette::Highlight}};
        for (const auto& [text, background] : pairs) {
            const double ratio = contrastRatio(palette.color(text), palette.color(background));
            if (ratio < kTextRatio) {
                failures << QStringLiteral("%1 theme: palette text %2 on %3 is %4:1, below 4.5:1")
                                .arg(inEffect, palette.color(text).name(), palette.color(background).name())
                                .arg(ratio, 0, 'f', 2);
            }
        }
        notes << QStringLiteral("%1 theme: window %2, text %3 (%4:1)")
                     .arg(inEffect, palette.color(QPalette::Window).name(),
                          palette.color(QPalette::WindowText).name())
                     .arg(contrastRatio(palette.color(QPalette::WindowText), palette.color(QPalette::Window)),
                          0, 'f', 2);
        // Labels with a style sheet (keyboard-readable ones) must take the new palette too.
        int labels = 0;
        for (QLabel* label : window->findChildren<QLabel*>()) {
            if (!hasFocusFrame(label) || !label->isVisible() || !label->isEnabled() ||
                label->text().isEmpty()) {
                continue;
            }
            ++labels;
            const QColor text = label->palette().color(QPalette::WindowText);
            if (const double ratio = contrastRatio(text, palette.color(QPalette::Window));
                ratio < kTextRatio) {
                failures << QStringLiteral("%1 theme: label '%2' has text %3 on %4 (%5:1)")
                                .arg(inEffect, label->text().left(40), text.name(),
                                     palette.color(QPalette::Window).name())
                                .arg(ratio, 0, 'f', 2);
            }
        }
        notes << QStringLiteral("%1 theme: %2 keyboard-readable labels checked").arg(inEffect).arg(labels);
        notes << measureSelection(dialog, outputDirectory, inEffect, failures);
        checkToolTiles(window, outputDirectory, inEffect, notes, failures);
        QString checkNote;
        if (const QString failure = checkPlainCheckBox(window, outputDirectory, checkNote);
            !failure.isEmpty()) {
            failures << QStringLiteral("%1 theme: %2").arg(inEffect, failure);
        }
        notes << QStringLiteral("%1 theme: %2").arg(inEffect, checkNote);
        QString previewNote;
        if (const QString failure = checkFalloffPreview(window, previewNote); !failure.isEmpty()) {
            failures << QStringLiteral("%1 theme: %2").arg(inEffect, failure);
        }
        notes << QStringLiteral("%1 theme: %2").arg(inEffect, previewNote);
        if (!outputDirectory.isEmpty() && window->screen() != nullptr) {
            window->raise();
            window->activateWindow();
            for (int i = 0; i < 10; ++i) {
                QCoreApplication::processEvents();
            }
            window->screen()
                ->grabWindow(window->winId())
                .save(QDir(outputDirectory).filePath(QStringLiteral("main_window_%1.png").arg(name)));
        }
    }
    if (!(windowLuminance[0] > windowLuminance[1] + 0.3)) {
        failures << QStringLiteral("the Light and Dark themes did not change the window colour (luminance %1 "
                                   "and %2)")
                        .arg(windowLuminance[0], 0, 'f', 3)
                        .arg(windowLuminance[1], 0, 'f', 3);
    }
    applyColourTheme(ColourTheme::System);
    QCoreApplication::processEvents();
}

// Every item view (list, table) that Tab reaches must use ItemDelegate and show that it
// has focus: its current item, grabbed with the view focused and again after Tab moved
// focus on, must differ in a frame of at least 3:1 against what was there before
// (WCAG 2.2 focus appearance). Windows 11 draws no focus frame on items at all.
struct FocusChange {
    int strongPixels = 0; // pixels whose colour changed by 3:1 or more
    int needed = 0;       // at least the current cell's width, in device pixels
    double strongest = 1.0;
};

// Makes `view` visible: shows the docks it is in and the stacked pages (tabs) it is on.
void bringIntoView(QAbstractItemView* view) {
    for (QWidget* child = view; child != nullptr; child = child->parentWidget()) {
        if (auto* stack = qobject_cast<QStackedWidget*>(child->parentWidget())) {
            stack->setCurrentWidget(child);
        }
        if (auto* dock = qobject_cast<QDockWidget*>(child)) {
            dock->show();
            dock->raise();
        }
    }
}

// The next widget after `widget` that Tab can reach, other than `widget` itself.
QWidget* nextTabStop(QWidget* widget) {
    for (QWidget* next = widget->nextInFocusChain(); next != widget; next = next->nextInFocusChain()) {
        if ((next->focusPolicy() & Qt::TabFocus) && next->isVisible() && next->isEnabled() &&
            next->window() == widget->window()) {
            return next;
        }
    }
    return nullptr;
}

QImage grabView(QAbstractItemView* view) {
    for (int i = 0; i < 5; ++i) {
        QCoreApplication::processEvents();
    }
    return view->viewport()->grab().toImage();
}

FocusChange compareFocus(const QImage& focused, const QImage& unfocused, int neededPixels) {
    FocusChange change;
    change.needed = neededPixels;
    if (focused.size() != unfocused.size()) {
        return change;
    }
    for (int y = 0; y < focused.height(); ++y) {
        for (int x = 0; x < focused.width(); ++x) {
            const QRgb a = focused.pixel(x, y);
            const QRgb b = unfocused.pixel(x, y);
            if (a == b) {
                continue;
            }
            const double ratio = contrastRatio(QColor(a), QColor(b));
            change.strongest = std::max(change.strongest, ratio);
            if (ratio >= kIndicatorRatio) {
                ++change.strongPixels;
            }
        }
    }
    return change;
}

void checkItemViewFocus(QWidget* root, const QString& where, const QString& outputDirectory,
                        QStringList& notes, QStringList& failures) {
    QWidget* focusBefore = QApplication::focusWidget();
    root->show();
    root->activateWindow();
    for (QAbstractItemView* view : root->findChildren<QAbstractItemView*>()) {
        // Headers take no focus; a combo box's list is a popup window of its own, which
        // shows its current item as the selection.
        if (!(view->focusPolicy() & Qt::TabFocus) || view->window() != root) {
            continue;
        }
        const QString name = view->accessibleName().isEmpty() ? view->objectName() : view->accessibleName();
        if (qobject_cast<ItemDelegate*>(view->itemDelegate()) == nullptr) {
            failures << QStringLiteral("%1: the item view '%2' does not use ItemDelegate").arg(where, name);
            continue;
        }
        bringIntoView(view);
        if (view->model() == nullptr || view->model()->rowCount() == 0) {
            failures
                << QStringLiteral("%1: the item view '%2' has no rows to check focus on").arg(where, name);
            continue;
        }
        const QModelIndex current = view->model()->index(0, 0);
        view->setCurrentIndex(current);
        view->setFocus(Qt::TabFocusReason);
        const QImage focused = grabView(view);
        const bool hadFocus = view->hasFocus();
        if (QWidget* next = nextTabStop(view)) {
            next->setFocus(Qt::TabFocusReason);
        }
        const QImage unfocused = grabView(view);
        if (!hadFocus || view->hasFocus()) {
            failures << QStringLiteral("%1: could not move focus into and out of '%2'").arg(where, name);
            continue;
        }
        const double scale = focused.devicePixelRatio();
        const FocusChange change =
            compareFocus(focused, unfocused, static_cast<int>(view->visualRect(current).width() * scale));
        if (!outputDirectory.isEmpty()) {
            QString file = name.toLower();
            file.replace(QLatin1Char(' '), QLatin1Char('_'));
            const QString stem = QDir(outputDirectory).filePath(QStringLiteral("item_focus_%1_").arg(file));
            focused.save(stem + QStringLiteral("focused.png"));
            unfocused.save(stem + QStringLiteral("unfocused.png"));
        }
        const QString note = QStringLiteral("%1 '%2' focus (%3): %4 pixels changed by 3:1 or more (need %5), "
                                            "strongest %6:1")
                                 .arg(where, name, QApplication::style()->name())
                                 .arg(change.strongPixels)
                                 .arg(change.needed)
                                 .arg(change.strongest, 0, 'f', 2);
        notes << note;
        if (change.strongPixels < change.needed) {
            failures << QStringLiteral("%1: no visible focus frame").arg(note);
        }
    }
    if (focusBefore != nullptr) {
        focusBefore->setFocus(Qt::OtherFocusReason); // the steps after this send keys to it
    }
}

// The mirror status and the stroke's "not mirrored" message name the mode chosen: Tangent said
// "Topological mirror found" (QA 2026-10). Leaves the mirror off.
void checkMirrorStatus(MainWindow* window, QStringList& failures) {
    SymmetryController* symmetry = window->symmetry();
    const std::pair<SymmetryController::Choice, QString> modes[] = {
        {SymmetryController::Choice::Tangent, QStringLiteral("angent")},
        {SymmetryController::Choice::Topological, QStringLiteral("opological")}};
    for (const auto& [choice, word] : modes) {
        symmetry->setChoice(choice);
        const QString other =
            word == QStringLiteral("angent") ? QStringLiteral("opological") : QStringLiteral("angent");
        if (!symmetry->status().contains(word) || symmetry->details().contains(other) ||
            symmetry->status().contains(other)) {
            failures << QStringLiteral("mirror status for t%1: '%2' / '%3'")
                            .arg(word, symmetry->status(), symmetry->details());
        } // So does the stroke's "not mirrored" message (QA 2026-10).
        if (const QString unmirrored = symmetry->unmirroredStrokeMessage();
            !unmirrored.contains(word) || unmirrored.contains(other)) {
            failures << QStringLiteral("unmirrored stroke message for t%1: '%2'").arg(word, unmirrored);
        }
    }
    symmetry->setChoice(SymmetryController::Choice::Off);
}

} // namespace

QStringList duplicateMnemonics(QWidget* window) {
    std::vector<Mnemonic> found;
    const auto add = [&found](const QWidget* widget, const QString& text) {
        const QChar letter = mnemonicOf(text);
        if (!letter.isNull()) {
            found.push_back({letter, withoutAmpersands(text), pagesOf(widget)});
        }
    };
    for (const QAbstractButton* button : window->findChildren<QAbstractButton*>()) {
        add(button, button->text());
    }
    for (const QLabel* label : window->findChildren<QLabel*>()) {
        if (label->buddy() != nullptr) {
            add(label, label->text());
        }
    }
    for (const QGroupBox* box : window->findChildren<QGroupBox*>()) {
        add(box, box->title());
    }
    for (const QTabBar* bar : window->findChildren<QTabBar*>()) {
        for (int i = 0; i < bar->count(); ++i) {
            add(bar, bar->tabText(i));
        }
    }
    for (const QMenuBar* bar : window->findChildren<QMenuBar*>()) {
        for (const QAction* menu : bar->actions()) {
            add(bar, menu->text());
        }
    }
    QStringList clashes;
    for (std::size_t i = 0; i < found.size(); ++i) {
        for (std::size_t j = i + 1; j < found.size(); ++j) {
            if (found[i].letter == found[j].letter && canShowTogether(found[i], found[j])) {
                clashes << QStringLiteral("Alt+%1: '%2', '%3'")
                               .arg(found[i].letter.toUpper(), found[i].text, found[j].text);
            }
        }
    }
    return clashes;
}

// The Windows 11 style draws its small icons as glyphs of the Segoe Fluent Icons font. A Qt
// built without HarfBuzz drops those private-use characters, so submenus had no arrow and
// checked menu items no tick, nor did combo boxes, spin boxes or dock buttons have theirs
// (owner hand test 2026-12-03; vcpkg.json now turns Qt's harfbuzz on). Paints a checked
// submenu item with the application's style on a transparent image and counts the inked
// pixels where the tick and the arrow go, either side of the text (Qt 6.11.2, Windows 11
// style at 100 %: tick 17, arrow 14; none without HarfBuzz).
void checkMenuIcons(QStringList& notes, QStringList& failures) {
    QMenu menu;
    QStyleOptionMenuItem option;
    option.initFrom(&menu);
    option.state = QStyle::State_Enabled;
    option.menuItemType = QStyleOptionMenuItem::SubMenu;
    option.checkType = QStyleOptionMenuItem::NonExclusive;
    option.checked = true;
    option.menuHasCheckableItems = true;
    option.text = QStringLiteral("Humans");
    option.font = menu.font();
    option.rect = QRect(0, 0, 240, 32);
    QImage image(option.rect.size(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter painter(&image);
        QApplication::style()->drawControl(QStyle::CE_MenuItem, &option, &painter, &menu);
    }
    const int checkEnd = 8 + QApplication::style()->pixelMetric(QStyle::PM_IndicatorWidth, &option, &menu);
    const auto inked = [&image](int from, int to) {
        int count = 0;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = from; x < to; ++x) {
                // The glyphs are thin anti-aliased strokes; with them dropped nothing is drawn.
                count += qAlpha(image.pixel(x, y)) >= 32 ? 1 : 0;
            }
        }
        return count;
    };
    const int tick = inked(0, checkEnd);
    const int arrow = inked(image.width() - 28, image.width());
    notes << QStringLiteral("menu icons: tick %1 px, submenu arrow %2 px").arg(tick).arg(arrow);
    if (tick < 4 || arrow < 4) {
        failures << QStringLiteral(
                        "a checked submenu item is drawn without its tick (%1 px) or its arrow (%2 px): "
                        "the style's icon glyphs are not drawn")
                        .arg(tick)
                        .arg(arrow);
    }
}

QStringList runUiChecks(MainWindow* window, const QString& outputDirectory, QStringList& notes) {
    QStringList failures;
    checkMenuIcons(notes, failures);
    for (const QString& clash : duplicateMnemonics(window)) {
        failures << QStringLiteral("main window mnemonic clash %1").arg(clash);
    }
    checkShellLayout(window, notes, failures); // first, on the layout as the window starts
    checkFocusFrames(window, QStringLiteral("main window"), failures);
    checkItemViewFocus(window, QStringLiteral("main window"), outputDirectory, notes, failures);

    PreferencesDialog dialog(window->hotkeys()->map(), window->hotkeys()->actions(), NavigationPreferences{},
                             input::builtinSchemes(), platform::TabletApi::WindowsInk, AutosavePreferences{},
                             DisplayPreferences{}, window);
    for (const QString& clash : duplicateMnemonics(&dialog)) {
        failures << QStringLiteral("Preferences mnemonic clash %1").arg(clash);
    }
    checkFocusFrames(&dialog, QStringLiteral("Preferences"), failures);
    checkItemViewFocus(&dialog, QStringLiteral("Preferences"), outputDirectory, notes, failures);
    dialog.hide();
    checkBothThemes(window, dialog, outputDirectory, notes, failures);

    checkShortcutPrompt(window, failures);
    checkHotkeyLoadConflicts(window, failures);
    checkHotkeyImport(window, failures);
    checkCurveEditorKeyboard(window, outputDirectory, notes, failures);
    checkStrokeSettings(window, notes, failures);
    checkMnemonicFocusInView(window, notes, failures);
    checkPanelKeyboard(window, notes, failures);
    checkHotkeysAfterPanelClick(window, notes, failures);
    checkNarrowWindows(window, outputDirectory, notes, failures);
    checkPaintingLayout(window, outputDirectory, notes, failures);
    checkDialogsFit(window, outputDirectory, notes, failures);
    checkMirrorStatus(window, failures);
    checkToolSummary(window, notes, failures);
    return failures;
}

} // namespace cumadh::app
