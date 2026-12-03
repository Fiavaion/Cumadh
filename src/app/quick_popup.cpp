#include "app/quick_popup.h"

#include "app/alpha_shelf.h"
#include "app/paint_controller.h"
#include "app/properties/falloff_section.h"
#include "app/properties/stamp_section.h"
#include "app/stroke_controller.h"
#include "sculpt/brush_preset.h"
#include "sculpt/falloff_curve.h"

#include <QAction>
#include <QComboBox>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

namespace cumadh::app {
namespace {

constexpr int kSliderMaxSize = 500; // as the Properties panel's Brush section (the box goes higher)

QHBoxLayout* sliderRow(QSlider* slider, QSpinBox* box) {
    auto* row = new QHBoxLayout;
    row->addWidget(slider, 1);
    row->addWidget(box);
    return row;
}

} // namespace

QuickPopup::QuickPopup(StrokeController* strokes, PaintController* paint, AlphaShelf* stamps, QAction* toggle,
                       QWidget* returnFocusTo, QWidget* parent)
    : QFrame(parent, Qt::Popup), m_strokes(strokes), m_paint(paint), m_stamps(stamps), m_toggle(toggle),
      m_returnFocusTo(returnFocusTo) {
    setAttribute(Qt::WA_DeleteOnClose);
    setFrameShape(QFrame::StyledPanel);
    setObjectName(QStringLiteral("quickPopup"));
    setAccessibleName(tr("Quick brush settings"));

    m_heading = new QLabel(this);
    QFont bold = m_heading->font();
    bold.setBold(true);
    m_heading->setFont(bold);

    // MUDBOX_PARITY §3 Size and Strength, as the Properties panel's Brush section shows them.
    m_sizeSlider = new QSlider(Qt::Horizontal, this);
    m_sizeSlider->setRange(1, kSliderMaxSize);
    m_sizeBox = new QSpinBox(this);
    m_sizeBox->setRange(1, static_cast<int>(sculpt::BrushPreset::kMaxSize));
    m_sizeBox->setSuffix(tr(" px"));
    m_strengthSlider = new QSlider(Qt::Horizontal, this);
    m_strengthSlider->setRange(0, 100);
    m_strengthBox = new QSpinBox(this);
    m_strengthBox->setRange(0, 100);
    for (QWidget* size : {static_cast<QWidget*>(m_sizeSlider), static_cast<QWidget*>(m_sizeBox)}) {
        size->setAccessibleName(tr("Size in screen pixels"));
    }
    for (QWidget* strength :
         {static_cast<QWidget*>(m_strengthSlider), static_cast<QWidget*>(m_strengthBox)}) {
        strength->setAccessibleName(tr("Strength"));
    }
    m_sizeSlider->setFocusPolicy(Qt::StrongFocus);
    m_strengthSlider->setFocusPolicy(Qt::StrongFocus);

    // §4 falloff presets; the curve itself is edited in the Properties panel.
    m_falloff = new QComboBox(this);
    for (const sculpt::FalloffPreset& preset : sculpt::falloffPresets()) {
        m_falloff->addItem(falloffPresetName(preset.id));
    }
    //: The falloff list's entry for a curve that matches no preset
    m_falloff->addItem(tr("Custom")); // last: shown, not chosen
    m_falloff->setAccessibleName(tr("Falloff preset"));
    m_editFalloff = new QPushButton(tr("&Edit Curve…"), this);
    m_editFalloff->setToolTip(tr("Close this and show the falloff curve editor in the Properties panel"));

    // §5 the brush's stamp: the stamp library opens as a popup at this button.
    m_stamp = new QToolButton(this);
    m_stamp->setObjectName(QStringLiteral("quickPopup.stamp"));
    m_stamp->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_stamp->setIconSize(QSize(AlphaShelf::kThumbnailSize / 2, AlphaShelf::kThumbnailSize / 2));
    m_stamp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    m_stamp->setFocusPolicy(Qt::StrongFocus);

    // Alt letters unique within the popup (its own window, so they do not meet the main window's).
    auto* sizeLabel = new QLabel(tr("Si&ze:"), this);
    sizeLabel->setBuddy(m_sizeBox);
    auto* strengthLabel = new QLabel(tr("S&trength:"), this);
    strengthLabel->setBuddy(m_strengthBox);
    auto* falloffLabel = new QLabel(tr("&Falloff:"), this);
    falloffLabel->setBuddy(m_falloff);
    auto* stampLabel = new QLabel(tr("St&amp:"), this);
    stampLabel->setBuddy(m_stamp);
    m_hint = new QLabel(this);
    m_hint->setWordWrap(true);

    auto* falloffRow = new QHBoxLayout;
    falloffRow->addWidget(m_falloff, 1);
    falloffRow->addWidget(m_editFalloff);
    auto* form = new QFormLayout;
    form->addRow(sizeLabel, sliderRow(m_sizeSlider, m_sizeBox));
    form->addRow(strengthLabel, sliderRow(m_strengthSlider, m_strengthBox));
    form->addRow(falloffLabel, falloffRow);
    form->addRow(stampLabel, m_stamp);
    auto* layout = new QVBoxLayout(this);
    layout->addWidget(m_heading);
    layout->addLayout(form);
    layout->addWidget(m_hint);
    // Tab order: Size, then Strength (box before slider: the box is where the focus starts), then
    // the falloff and the stamp; Tab from the last goes round to the first (one window).
    QWidget::setTabOrder(m_sizeBox, m_sizeSlider);
    QWidget::setTabOrder(m_sizeSlider, m_strengthBox);
    QWidget::setTabOrder(m_strengthBox, m_strengthSlider);
    QWidget::setTabOrder(m_strengthSlider, m_falloff);
    QWidget::setTabOrder(m_falloff, m_editFalloff);
    QWidget::setTabOrder(m_editFalloff, m_stamp);

    // StrokeController's setters act on the brush the next stroke uses (sculpt or paint).
    const auto setSize = [this](int value) { m_strokes->setSize(static_cast<float>(value)); };
    const auto setStrength = [this](int value) { m_strokes->setStrength(static_cast<float>(value)); };
    connect(m_sizeSlider, &QSlider::valueChanged, this, setSize);
    connect(m_sizeBox, &QSpinBox::valueChanged, this, setSize);
    connect(m_strengthSlider, &QSlider::valueChanged, this, setStrength);
    connect(m_strengthBox, &QSpinBox::valueChanged, this, setStrength);
    connect(m_falloff, &QComboBox::activated, this, [this](int index) {
        const auto& presets = sculpt::falloffPresets();
        if (index >= 0 && index < static_cast<int>(presets.size())) {
            m_strokes->setFalloff(presets[static_cast<std::size_t>(index)].curve);
        }
    });
    connect(m_editFalloff, &QPushButton::clicked, this, [this] {
        close();
        emit editFalloffRequested();
    });
    connect(m_stamp, &QToolButton::clicked, this, &QuickPopup::chooseStampRequested);
    connect(m_strokes, &StrokeController::settingsChanged, this, &QuickPopup::sync);
    connect(m_strokes, &StrokeController::brushChanged, this, &QuickPopup::sync);
    connect(m_paint, &PaintController::settingsChanged, this, &QuickPopup::sync);
    connect(m_paint, &PaintController::brushChanged, this, &QuickPopup::sync);
    connect(m_paint, &PaintController::modeChanged, this, &QuickPopup::sync);
    connect(m_stamps, &AlphaShelf::changed, this, &QuickPopup::sync);
    sync();

    installEventFilter(this);
    for (QWidget* child : findChildren<QWidget*>()) {
        child->installEventFilter(this);
    }
}

void QuickPopup::sync() {
    const sculpt::BrushPreset& preset = m_strokes->activePreset();
    const bool painting = m_paint->paintMode();
    //: %1 the brush's name, such as "Wax" or "Airbrush"
    m_heading->setText(painting ? tr("Paint brush: %1").arg(paintBrushTitle(m_paint->brush()))
                                : tr("Sculpt brush: %1").arg(brushName(m_strokes->brush())));
    {
        const QSignalBlocker a(m_sizeSlider);
        const QSignalBlocker b(m_sizeBox);
        const QSignalBlocker c(m_strengthSlider);
        const QSignalBlocker d(m_strengthBox);
        m_sizeSlider->setValue(std::min(static_cast<int>(preset.size), kSliderMaxSize));
        m_sizeBox->setValue(static_cast<int>(preset.size));
        m_strengthSlider->setValue(static_cast<int>(preset.strength));
        m_strengthBox->setValue(static_cast<int>(preset.strength));
    }
    // The preset the falloff equals, else Custom (the last entry).
    const auto& presets = sculpt::falloffPresets();
    int match = static_cast<int>(presets.size());
    for (std::size_t k = 0; k < presets.size(); ++k) {
        if (presets[k].curve == preset.falloff) {
            match = static_cast<int>(k);
            break;
        }
    }
    {
        const QSignalBlocker block(m_falloff);
        m_falloff->setCurrentIndex(match);
    }
    showAlphaOnButton(m_stamp, *m_stamps,
                      preset.stamp.enabled ? QString::fromStdString(preset.stamp.image) : QString(),
                      tr("None (no stamp)"), tr("Stamp"));
    const QString key =
        m_toggle != nullptr ? m_toggle->shortcut().toString(QKeySequence::NativeText) : QString();
    //: %1 the quick popup's own key, such as "Shift+Space"
    m_hint->setText(key.isEmpty() ? tr("Esc closes this.") : tr("Esc or %1 closes this.").arg(key));
}

void QuickPopup::openAt(const QPoint& globalPoint, bool centred) {
    adjustSize();
    const QSize size = sizeHint().expandedTo(minimumSizeHint());
    resize(size);
    QRect place(globalPoint, size);
    if (centred) {
        place.moveCenter(globalPoint);
    }
    if (const QScreen* screen = QGuiApplication::screenAt(globalPoint)) {
        const QRect area = screen->availableGeometry();
        place.moveLeft(std::max(area.left(), std::min(place.left(), area.right() - size.width() + 1)));
        place.moveTop(std::max(area.top(), std::min(place.top(), area.bottom() - size.height() + 1)));
    }
    move(place.topLeft());
    show();
    m_sizeBox->setFocus(Qt::PopupFocusReason);
    m_sizeBox->selectAll(); // type a size straight away
}

bool QuickPopup::closesPopup(const QKeyEvent* event) const {
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        return true;
    }
    const QKeySequence own = m_toggle != nullptr ? m_toggle->shortcut() : QKeySequence();
    return !own.isEmpty() && own.count() == 1 && own[0] == event->keyCombination();
}

bool QuickPopup::eventFilter(QObject* watched, QEvent* event) {
    // The close keys win over the focused control (a spin box would type the Space of
    // Shift+Space): the override is taken, then the press closes the popup.
    if (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (closesPopup(key)) {
            key->accept();
            if (event->type() == QEvent::KeyPress) {
                close();
            }
            return true;
        }
    }
    return QFrame::eventFilter(watched, event);
}

void QuickPopup::hideEvent(QHideEvent* event) {
    QFrame::hideEvent(event);
    if (m_returnFocusTo != nullptr) {
        m_returnFocusTo->activateWindow();
        m_returnFocusTo->setFocus(Qt::PopupFocusReason);
    }
}

} // namespace cumadh::app
