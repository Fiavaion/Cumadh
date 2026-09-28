#include "app/smoke_ui_checks.h"

#include "app/hotkeys.h"
#include "app/main_window.h"
#include "app/preferences/preferences_dialog.h"
#include "app/preferences/shortcut_capture_dialog.h"
#include "app/widget_keys.h"

#include <QAbstractButton>
#include <QAction>
#include <QApplication>
#include <QColor>
#include <QDir>
#include <QFile>
#include <QGroupBox>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMap>
#include <QMenuBar>
#include <QPixmap>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QTableWidget>

#include <algorithm>
#include <cmath>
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

// WCAG 2.2 relative luminance and contrast ratio.
double luminance(QRgb colour) {
    const auto channel = [](int value) {
        const double c = value / 255.0;
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(qRed(colour)) + 0.7152 * channel(qGreen(colour)) +
           0.0722 * channel(qBlue(colour));
}

double contrast(QRgb a, QRgb b) {
    const double la = luminance(a);
    const double lb = luminance(b);
    return (std::max(la, lb) + 0.05) / (std::min(la, lb) + 0.05);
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

// What marks the selected row, measured against an unselected row: the row's fill, and
// the strongest pixel in the first few pixels of its (empty) Status cell, where the
// Windows 11 style draws an accent bar on the current row.
struct SelectionContrast {
    QRgb fill = 0;
    QRgb plain = 0;
    double fillRatio = 1.0;
    double barRatio = 1.0;
};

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
    const auto pixelAt = [&](int row, int xFromRight) {
        const QRect cell = table->visualRect(table->model()->index(row, 0));
        return image.pixel(scaled(cell.right() - xFromRight), scaled(cell.center().y()));
    };
    SelectionContrast result;
    // Past the end of the command's text, so the fill, not the letters, is sampled.
    result.fill = pixelAt(selectedRow, 8);
    result.plain = pixelAt(plainRow, 8);
    result.fillRatio = contrast(result.fill, result.plain);
    const QRect status = table->visualRect(table->model()->index(selectedRow, 2));
    for (int y = scaled(status.top()); y < scaled(status.bottom()); ++y) {
        for (int x = scaled(status.left()); x < scaled(status.left() + 8); ++x) {
            result.barRatio = std::max(result.barRatio, contrast(image.pixel(x, y), result.plain));
        }
    }
    return result;
}

QString describe(const SelectionContrast& c) {
    return QStringLiteral("fill %1 on %2 = %3:1, accent bar %4:1")
        .arg(QColor(c.fill).name(), QColor(c.plain).name())
        .arg(c.fillRatio, 0, 'f', 2)
        .arg(c.barRatio, 0, 'f', 2);
}

// The hotkey table's selection in the Windows 11 style (the only style where it was in
// doubt), with the table focused and after Tab has moved focus on (to the buttons the
// selection applies to). Returns a note; adds a failure below 3:1.
QString measureSelection(PreferencesDialog& dialog, const QString& outputDirectory, QStringList& failures) {
    const QString style = QApplication::style()->name();
    if (style.compare(QStringLiteral("windows11"), Qt::CaseInsensitive) != 0) {
        return QStringLiteral("hotkey selection contrast not measured (style %1)").arg(style);
    }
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
    // Row 1 has no status text, so its Status cell shows only the selection.
    table->setCurrentCell(1, 0);
    const QDir output(outputDirectory);
    const SelectionContrast focused = sampleSelection(
        table, 1, 3,
        outputDirectory.isEmpty() ? QString() : output.filePath(QStringLiteral("hotkey_selection.png")));
    table->nextInFocusChain()->setFocus(Qt::TabFocusReason);
    const SelectionContrast unfocused = sampleSelection(
        table, 1, 3,
        outputDirectory.isEmpty() ? QString()
                                  : output.filePath(QStringLiteral("hotkey_selection_unfocused.png")));
    dialog.hide();
    const QString note = QStringLiteral("hotkey selection (%1): focused %2; unfocused %3")
                             .arg(style, describe(focused), describe(unfocused));
    for (const SelectionContrast* state : {&focused, &unfocused}) {
        if (std::max(state->fillRatio, state->barRatio) < 3.0) {
            failures << QStringLiteral("%1: below 3:1").arg(note);
            break;
        }
    }
    return note;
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
    notes << measureSelection(dialog, outputDirectory, failures);

    checkShortcutPrompt(window, failures);
    checkHotkeyLoadConflicts(window, failures);
    return failures;
}

} // namespace cre::app
