#include "app/smoke_ui_checks.h"

#include "app/colour_contrast.h"
#include "app/hotkeys.h"
#include "app/main_window.h"
#include "app/preferences/preferences_dialog.h"
#include "app/preferences/shortcut_capture_dialog.h"
#include "app/widget_keys.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QCursor>
#include <QDir>
#include <QFile>
#include <QFontMetrics>
#include <QGroupBox>
#include <QGuiApplication>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMap>
#include <QMenuBar>
#include <QPixmap>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleHints>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>

#include <algorithm>
#include <utility>
#include <vector>

namespace cre::app {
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
    file.write(R"({"format": "cre-hotkeys", "version": 1, "hotkeys": {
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

// What marks the selected row, measured against an unselected row: the row's fill
// (WCAG 3:1 for a UI indicator; the hover fill is too faint to be mistaken for it) and
// the command's text on that fill (4.5:1).
struct SelectionContrast {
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
    result.fillRatio = contrastRatio(QColor(result.fill), QColor(result.plain));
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
    return QStringLiteral("fill %1 on %2 = %3:1, text %4 on the fill = %5:1")
        .arg(QColor(c.fill).name(), QColor(c.plain).name())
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
    tabs->setCurrentIndex(1);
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
            failures << QStringLiteral("%1: the selection needs a 3:1 fill and 4.5:1 text").arg(note);
            break;
        }
    }
    return note;
}

// Measures in the light and the dark colour scheme, then gives the choice back to the
// system. Where the platform cannot switch (the scheme stays as it was), the second
// measurement repeats the first and the note says which scheme was in effect.
QStringList measureSelectionInBothSchemes(PreferencesDialog& dialog, const QString& outputDirectory,
                                          QStringList& failures) {
    QStyleHints* hints = QGuiApplication::styleHints();
    QStringList notes;
    const std::pair<Qt::ColorScheme, QString> schemes[] = {{Qt::ColorScheme::Light, QStringLiteral("light")},
                                                           {Qt::ColorScheme::Dark, QStringLiteral("dark")}};
    for (const auto& [requested, name] : schemes) {
        hints->setColorScheme(requested);
        for (int i = 0; i < 5; ++i) {
            QCoreApplication::processEvents();
        }
        const QString inEffect =
            hints->colorScheme() == requested ? name : name + QStringLiteral("-unavailable");
        notes << measureSelection(dialog, outputDirectory, inEffect, failures);
    }
    hints->unsetColorScheme();
    QCoreApplication::processEvents();
    return notes;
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

QStringList runUiChecks(MainWindow* window, const QString& outputDirectory, QStringList& notes) {
    QStringList failures;
    for (const QString& clash : duplicateMnemonics(window)) {
        failures << QStringLiteral("main window mnemonic clash %1").arg(clash);
    }
    checkFocusFrames(window, QStringLiteral("main window"), failures);

    PreferencesDialog dialog(window->hotkeys()->map(), window->hotkeys()->actions(), NavigationPreferences{},
                             input::builtinSchemes(), platform::TabletApi::WindowsInk, window);
    for (const QString& clash : duplicateMnemonics(&dialog)) {
        failures << QStringLiteral("Preferences mnemonic clash %1").arg(clash);
    }
    checkFocusFrames(&dialog, QStringLiteral("Preferences"), failures);
    notes << measureSelectionInBothSchemes(dialog, outputDirectory, failures);

    checkShortcutPrompt(window, failures);
    checkHotkeyLoadConflicts(window, failures);
    return failures;
}

} // namespace cre::app
