#include "app/check_box_checks.h"

#include "app/colour_contrast.h"

#include <QApplication>
#include <QDir>
#include <QImage>
#include <QListWidget>
#include <QListWidgetItem>
#include <QStyle>
#include <QStyleOptionViewItem>

#include <cmath>
#include <map>

namespace cre::app {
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

} // namespace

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
            .arg(QApplication::style()->name());
    return mark >= needed && changed >= needed
               ? QString()
               : QStringLiteral("%1: the checked state is not visible").arg(note);
}

} // namespace cre::app
