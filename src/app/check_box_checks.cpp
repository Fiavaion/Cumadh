#include "app/check_box_checks.h"

#include "app/colour_contrast.h"

#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QImage>
#include <QListWidget>
#include <QListWidgetItem>
#include <QProxyStyle>
#include <QStyle>
#include <QStyleOptionButton>
#include <QStyleOptionViewItem>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>

namespace cumadh::app {
namespace {

constexpr double kIndicatorRatio = 3.0; // WCAG 2.2 non-text contrast
// Pixels of the indicator that must change by 3:1 between checked and unchecked: a
// check mark's strokes at 1x cover far more than this.
constexpr int kMinimumChangedPixels = 6;

QImage renderRow(QListWidget* view) {
    view->viewport()->update();
    QApplication::processEvents();
    return view->viewport()->grab().toImage().convertToFormat(QImage::Format_RGB32);
}

// The platform style under Cumadh's (check_indicator.h), for the notes.
QString styleName() {
    const auto* proxy = qobject_cast<const QProxyStyle*>(QApplication::style());
    return proxy != nullptr ? proxy->baseStyle()->name() : QApplication::style()->name();
}

// The commonest colour of `rect` in `image`.
QRgb commonest(const QImage& image, const QRect& rect) {
    std::map<QRgb, int> counts;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        for (int x = rect.left(); x <= rect.right(); ++x) {
            if (image.rect().contains(x, y)) {
                ++counts[image.pixel(x, y)];
            }
        }
    }
    QRgb best = 0;
    int bestCount = -1;
    for (const auto& [colour, count] : counts) {
        if (count > bestCount) {
            best = colour;
            bestCount = count;
        }
    }
    return best;
}

// Pixels of `rect` in `image` at `ratio` or more against `colour`.
int pixelsAgainst(const QImage& image, const QRect& rect, const QColor& colour, double ratio) {
    int count = 0;
    for (int y = rect.top(); y <= rect.bottom(); ++y) {
        for (int x = rect.left(); x <= rect.right(); ++x) {
            if (image.rect().contains(x, y) && contrastRatio(QColor(image.pixel(x, y)), colour) >= ratio) {
                ++count;
            }
        }
    }
    return count;
}

} // namespace

QString checkPlainCheckBox(QWidget* parent, const QString& outputDirectory, QString& note) {
    auto* box = new QCheckBox(QStringLiteral("Check"), parent); // not shown to the user: no tr()
    box->setAutoFillBackground(true);                           // drawn on the window colour, as in a panel
    box->adjustSize();
    QStyleOptionButton option;
    option.initFrom(box);
    const QRect indicator = box->style()->subElementRect(QStyle::SE_CheckBoxIndicator, &option, box);
    const QColor window = box->palette().color(QPalette::Active, QPalette::Window);
    box->setChecked(true);
    const QImage checked = box->grab().toImage().convertToFormat(QImage::Format_RGB32);
    box->setChecked(false);
    const QImage unchecked = box->grab().toImage().convertToFormat(QImage::Format_RGB32);
    delete box;

    const double scale = checked.devicePixelRatio();
    const QRect pixels(static_cast<int>(std::floor(indicator.left() * scale)),
                       static_cast<int>(std::floor(indicator.top() * scale)),
                       static_cast<int>(std::ceil(indicator.width() * scale)),
                       static_cast<int>(std::ceil(indicator.height() * scale)));
    const QRect middle =
        pixels.adjusted(pixels.width() / 4, pixels.height() / 4, -pixels.width() / 4, -pixels.height() / 4);
    const QColor fill(commonest(checked, middle));
    // An unchecked box is the panel's base colour inside (after a live switch to Dark, Qt's
    // check box palette made it the accent colour: it read as checked, QA 2026-10).
    const QColor empty(commonest(unchecked, middle));
    const QColor panelBase = parent->palette().color(QPalette::Active, QPalette::Base);
    const bool emptyIsBase =
        std::max({std::abs(empty.red() - panelBase.red()), std::abs(empty.green() - panelBase.green()),
                  std::abs(empty.blue() - panelBase.blue())}) <= 2;
    const int tick = pixelsAgainst(checked, middle, fill, kIndicatorRatio);
    const int outline = pixelsAgainst(unchecked, pixels, window, kIndicatorRatio);
    const double fillRatio = contrastRatio(fill, window);
    // A box's outline: at least its four sides' length at 1x; a tick: kMinimumChangedPixels.
    const int outlineNeeded = static_cast<int>(std::ceil(2.0 * pixels.width()));
    const int tickNeeded = static_cast<int>(std::ceil(kMinimumChangedPixels * scale * scale));
    if (!outputDirectory.isEmpty()) {
        const QString stem = QDir(outputDirectory).filePath(QStringLiteral("check_plain_"));
        checked.save(stem + QStringLiteral("checked.png"));
        unchecked.save(stem + QStringLiteral("unchecked.png"));
    }
    note =
        QStringLiteral("plain check box (%1 style, window %2): unchecked outline %3 pixels at 3:1 or more "
                       "against the window (need %4), inside %9 (the panel's base %10); checked fill %5 at "
                       "%6:1 against the window, tick %7 pixels at 3:1 or more on it (need %8)")
            .arg(styleName(), window.name())
            .arg(outline)
            .arg(outlineNeeded)
            .arg(fill.name())
            .arg(fillRatio, 0, 'f', 2)
            .arg(tick)
            .arg(tickNeeded)
            .arg(empty.name(), panelBase.name());
    return outline >= outlineNeeded && tick >= tickNeeded && fillRatio >= kIndicatorRatio && emptyIsBase
               ? QString()
               : QStringLiteral("the plain check box's indicator is not visible enough: %1").arg(note);
}

QString checkSelectedCheckBoxes(QListWidget* view, const QString& name, const QString& outputDirectory,
                                QString& note) {
    QListWidgetItem* item = view->currentItem();
    if (item == nullptr || !(item->flags() & Qt::ItemIsUserCheckable)) {
        return QStringLiteral("%1: no checkable current row to measure").arg(name);
    }
    const Qt::CheckState saved = item->checkState();
    item->setSelected(true);
    view->setFocus(Qt::OtherFocusReason);
    view->scrollToItem(item);

    // Where the style draws the row's check box, in the viewport's logical pixels.
    QStyleOptionViewItem option;
    option.initFrom(view);
    option.rect = view->visualItemRect(item);
    option.features |= QStyleOptionViewItem::HasCheckIndicator | QStyleOptionViewItem::HasDisplay;
    option.text = item->text();
    const QRect check = view->style()->subElementRect(QStyle::SE_ItemViewItemCheckIndicator, &option, view);

    // The model's own signal paths (the panel toggles visibility) must not run: block them.
    const bool blocked = view->blockSignals(true);
    item->setCheckState(Qt::Checked);
    const QImage checked = renderRow(view);
    item->setCheckState(Qt::Unchecked);
    const QImage unchecked = renderRow(view);
    item->setCheckState(saved);
    view->blockSignals(blocked);
    renderRow(view);

    const double scale = checked.devicePixelRatio();
    const QRect pixels(static_cast<int>(std::floor(check.left() * scale)),
                       static_cast<int>(std::floor(check.top() * scale)),
                       static_cast<int>(std::ceil(check.width() * scale)),
                       static_cast<int>(std::ceil(check.height() * scale)));
    // The box's fill: the commonest colour of its middle half in the checked rendering.
    const QRect middle =
        pixels.adjusted(pixels.width() / 4, pixels.height() / 4, -pixels.width() / 4, -pixels.height() / 4);
    std::map<QRgb, int> counts;
    for (int y = middle.top(); y <= middle.bottom(); ++y) {
        for (int x = middle.left(); x <= middle.right(); ++x) {
            if (checked.rect().contains(x, y)) {
                ++counts[checked.pixel(x, y)];
            }
        }
    }
    QRgb fill = 0;
    int fillCount = -1;
    for (const auto& [colour, count] : counts) {
        if (count > fillCount) {
            fill = colour;
            fillCount = count;
        }
    }
    int mark = 0;
    int changed = 0;
    double strongest = 1.0;
    for (int y = pixels.top(); y <= pixels.bottom(); ++y) {
        for (int x = pixels.left(); x <= pixels.right(); ++x) {
            if (!checked.rect().contains(x, y)) {
                continue;
            }
            const double ratio = contrastRatio(QColor(checked.pixel(x, y)), QColor(unchecked.pixel(x, y)));
            strongest = std::fmax(strongest, ratio);
            changed += ratio >= kIndicatorRatio ? 1 : 0;
            if (middle.contains(x, y)) { // inside the box, not its outline
                mark += contrastRatio(QColor(checked.pixel(x, y)), QColor(fill)) >= kIndicatorRatio ? 1 : 0;
            }
        }
    }
    if (!outputDirectory.isEmpty()) {
        const QString stem = QDir(outputDirectory).filePath(QStringLiteral("check_%1_").arg(name.toLower()));
        checked.save(stem + QStringLiteral("checked.png"));
        unchecked.save(stem + QStringLiteral("unchecked.png"));
    }
    const int needed = static_cast<int>(std::ceil(kMinimumChangedPixels * scale * scale));
    note =
        QStringLiteral("%1: selected row's check box: a mark of %2 pixels at 3:1 or more on the box's fill "
                       "%3 (need %4); %5 pixels change by 3:1 or more between checked and unchecked, "
                       "strongest %6:1 (%7 style)")
            .arg(name)
            .arg(mark)
            .arg(QColor(fill).name())
            .arg(needed)
            .arg(changed)
            .arg(strongest, 0, 'f', 2)
            .arg(styleName());
    return mark >= needed && changed >= needed
               ? QString()
               : QStringLiteral("%1: the checked state is not visible").arg(note);
}

} // namespace cumadh::app
