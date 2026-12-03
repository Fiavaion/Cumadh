#include "app/viewport_filters_dock.h"

#include "app/item_delegate.h"
#include "app/lighting_controller.h"
#include "app/scroll_focus.h"
#include "app/view_modes_controller.h"
#include "app/widget_keys.h"
#include "render/matcap.h"

#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QImage>
#include <QLabel>
#include <QListWidget>
#include <QPixmap>
#include <QRadioButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cumadh::app {
namespace {

constexpr int kThumbnailPixels = 96; // drawn at 48 logical pixels: sharp up to 200 % scaling
constexpr int kThumbnailLogical = 48;

// The matcap library: as tall as its rows of thumbnails at the width it is given, so all
// five show without scrolling in a wide panel or a narrow one (more rows when narrow).
class MatcapList final : public QListWidget {
  public:
    using QListWidget::QListWidget;

  protected:
    void resizeEvent(QResizeEvent* event) override {
        QListWidget::resizeEvent(event);
        // The width without a scroll bar: at this height none is needed, so none shows.
        const QSize cell = gridSize();
        const int columns = std::max(1, (width() - 2 * frameWidth()) / std::max(1, cell.width()));
        const int rows = (count() + columns - 1) / columns;
        const int fitted = rows * cell.height() + 2 * frameWidth() + 4;
        if (fitted != minimumHeight() || fitted != maximumHeight()) {
            setFixedHeight(fitted);
        }
    }
};

QIcon matcapIcon(render::MatcapStyle style) {
    const render::MatcapImage matcap = render::generateMatcap(style, kThumbnailPixels);
    const QImage image(matcap.rgba.data(), static_cast<int>(matcap.size), static_cast<int>(matcap.size),
                       static_cast<int>(matcap.size) * 4, QImage::Format_RGBA8888);
    return QIcon(QPixmap::fromImage(image.copy())); // copy: the bytes go out of scope
}

QSpinBox* percentBox(QWidget* parent, const QString& name, int minimum, int maximum, const QString& tip) {
    auto* box = new QSpinBox(parent);
    box->setRange(minimum, maximum);
    box->setSuffix(QObject::tr(" %"));
    box->setAccessibleName(name);
    box->setToolTip(tip);
    box->setKeyboardTracking(false); // typed digits apply on Enter or leaving the box
    return box;
}

// A check box that is the command's toggle: clicking it triggers the command.
void bindToAction(QCheckBox* box, QAction* action) {
    box->setChecked(action->isChecked());
    QObject::connect(box, &QCheckBox::toggled, action, [action](bool on) {
        if (action->isChecked() != on) {
            action->trigger();
        }
    });
    QObject::connect(action, &QAction::toggled, box, [box](bool on) {
        const QSignalBlocker blocker(box);
        box->setChecked(on);
    });
}

} // namespace

QString matcapDisplayName(int index) {
    switch (render::kMatcapStyles.at(static_cast<std::size_t>(index))) {
    case render::MatcapStyle::Clay: return ViewportFiltersDock::tr("Clay");
    case render::MatcapStyle::RedWax: return ViewportFiltersDock::tr("Red Wax");
    case render::MatcapStyle::Porcelain: return ViewportFiltersDock::tr("White Porcelain");
    case render::MatcapStyle::Slate: return ViewportFiltersDock::tr("Dark Slate");
    case render::MatcapStyle::Cavity: return ViewportFiltersDock::tr("Cavity Grey");
    }
    return {};
}

ViewportFiltersDock::ViewportFiltersDock(ViewModesController* viewModes, LightingController* lighting,
                                         const Actions& actions, QWidget* parent)
    : QDockWidget(tr("Viewport Filters"), parent), m_viewModes(viewModes), m_lighting(lighting),
      m_actions(actions) {
    setObjectName(QStringLiteral("dock.viewportFilters"));
    auto* contents = new QWidget(this);
    auto* layout = new QVBoxLayout(contents);

    // §10 shading modes, one of three.
    auto* shading = new QGroupBox(tr("Shading"), contents);
    m_matcap = new QRadioButton(tr("Matcap"), shading);
    m_lit = new QRadioButton(tr("Lit (PBR)"), shading);
    m_flat = new QRadioButton(tr("Flat"), shading);
    m_matcap->setToolTip(tr("Shade with the chosen matcap: lighting painted on a sphere, for sculpting"));
    m_lit->setToolTip(tr("Shade with materials, lights and the environment (shows paint)"));
    m_flat->setToolTip(tr("Show every polygon as a flat facet, to see the mesh's density"));
    auto* group = new QButtonGroup(shading);
    auto* shadingLayout = new QVBoxLayout(shading);
    for (QRadioButton* button : {m_matcap, m_lit, m_flat}) {
        group->addButton(button);
        shadingLayout->addWidget(button);
    }
    const auto trigger = [](QAction* action) {
        if (!action->isChecked()) {
            action->trigger();
        }
    };
    connect(m_matcap, &QRadioButton::clicked, this, [this, trigger] { trigger(m_actions.matcap); });
    connect(m_lit, &QRadioButton::clicked, this, [this, trigger] { trigger(m_actions.lit); });
    connect(m_flat, &QRadioButton::clicked, this, [this, trigger] { trigger(m_actions.flat); });
    layout->addWidget(shading);

    // §10 "Matcap (with library)": thumbnails with their names.
    auto* matcapLabel = new QLabel(tr("Matcap:"), contents);
    m_matcaps = new MatcapList(contents);
    matcapLabel->setBuddy(m_matcaps);
    m_matcaps->setAccessibleName(tr("Matcap library"));
    m_matcaps->setAccessibleDescription(tr("Choose the matcap that Matcap shading uses"));
    m_matcaps->setViewMode(QListView::IconMode);
    m_matcaps->setMovement(QListView::Static);
    m_matcaps->setResizeMode(QListView::Adjust);
    m_matcaps->setWrapping(true);
    m_matcaps->setWordWrap(true);
    m_matcaps->setIconSize(QSize(kThumbnailLogical, kThumbnailLogical));
    m_matcaps->setGridSize(QSize(kThumbnailLogical + 28, kThumbnailLogical + 40)); // names wrap
    m_matcaps->setSelectionMode(QAbstractItemView::SingleSelection);
    installItemDelegate(m_matcaps); // a visible selection and focus frame (item_delegate.h)
    for (std::size_t i = 0; i < render::kMatcapStyles.size(); ++i) {
        auto* item = new QListWidgetItem(matcapIcon(render::kMatcapStyles[i]),
                                         matcapDisplayName(static_cast<int>(i)), m_matcaps);
        item->setToolTip(item->text());
    }
    connect(m_matcaps, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0 && row < static_cast<int>(render::kMatcapStyles.size())) {
            m_viewModes->setMatcap(render::kMatcapStyles[static_cast<std::size_t>(row)]);
        }
    });
    layout->addWidget(matcapLabel);
    layout->addWidget(m_matcaps);

    // §10 "Wireframe overlay", the View menu's W.
    m_wireframe = new QCheckBox(tr("Wireframe"), contents);
    m_wireframe->setToolTip(tr("Show the mesh's polygon edges"));
    bindToAction(m_wireframe, m_actions.wireframe);
    layout->addWidget(m_wireframe);

    // §10 viewport filters. Lengths are relative to the model's size, so a setting looks the
    // same on a small or a large mesh.
    auto* filters = new QGroupBox(tr("Filters"), contents);
    m_ambientOcclusion = new QCheckBox(tr("Ambient occlusion"), filters);
    m_ambientOcclusion->setToolTip(tr("Darken creases and hollows that light reaches less"));
    bindToAction(m_ambientOcclusion, m_actions.ambientOcclusion);
    m_aoStrength = percentBox(filters, tr("Ambient occlusion strength"), 0, ViewSettings::kMaxStrengthPercent,
                              tr("How dark occluded areas become"));
    m_aoRadius = percentBox(filters, tr("Ambient occlusion radius, as a percentage of the model's size"),
                            ViewSettings::kMinRadiusPercent, ViewSettings::kMaxRadiusPercent,
                            tr("How far around each point to look for occluding surface, as a share of the "
                               "model's size"));
    m_cavity = new QCheckBox(tr("Cavity"), filters);
    m_cavity->setToolTip(tr("Darken crevices and lighten ridges, to bring out fine detail"));
    bindToAction(m_cavity, m_actions.cavity);
    m_cavityStrength = percentBox(filters, tr("Cavity strength"), 0, ViewSettings::kMaxStrengthPercent,
                                  tr("How strongly crevices darken and ridges lighten"));
    auto* filterForm = new QFormLayout(filters);
    filterForm->addRow(m_ambientOcclusion);
    filterForm->addRow(tr("Strength:"), m_aoStrength);
    filterForm->addRow(tr("Radius:"), m_aoRadius);
    filterForm->addRow(m_cavity);
    filterForm->addRow(tr("Cavity strength:"), m_cavityStrength);
    const auto edit = [this](auto change) {
        render::ViewportFilters value = m_viewModes->filters();
        change(value);
        m_viewModes->setFilters(value);
    };
    connect(m_aoStrength, &QSpinBox::valueChanged, this, [edit](int percent) {
        edit([percent](render::ViewportFilters& f) { f.aoStrength = static_cast<float>(percent) / 100.0f; });
    });
    connect(m_aoRadius, &QSpinBox::valueChanged, this, [edit](int percent) {
        edit([percent](render::ViewportFilters& f) { f.aoRadius = static_cast<float>(percent) / 100.0f; });
    });
    connect(m_cavityStrength, &QSpinBox::valueChanged, this, [edit](int percent) {
        edit([percent](render::ViewportFilters& f) {
            f.cavityStrength = static_cast<float>(percent) / 100.0f;
        });
    });
    layout->addWidget(filters);
    layout->addStretch(1);

    setWidget(scrollingPanel(contents)); // narrow windows: scrolls
    keepKeysForWidgets(contents);

    connect(m_viewModes, &ViewModesController::changed, this, &ViewportFiltersDock::sync);
    connect(m_lighting, &LightingController::changed, this, &ViewportFiltersDock::sync);
    sync();
}

void ViewportFiltersDock::sync() {
    const render::ShadingMode shading = m_lighting->shading();
    for (auto [button, mode] :
         {std::pair{m_matcap, render::ShadingMode::Matcap}, std::pair{m_lit, render::ShadingMode::Lit},
          std::pair{m_flat, render::ShadingMode::Flat}}) {
        const QSignalBlocker blocker(button);
        button->setChecked(shading == mode);
    }
    for (std::size_t i = 0; i < render::kMatcapStyles.size(); ++i) {
        if (render::kMatcapStyles[i] == m_viewModes->matcap() &&
            m_matcaps->currentRow() != static_cast<int>(i)) {
            const QSignalBlocker blocker(m_matcaps);
            m_matcaps->setCurrentRow(static_cast<int>(i));
        }
    }
    const render::ViewportFilters& filters = m_viewModes->filters();
    const auto setPercent = [](QSpinBox* box, float fraction) {
        const QSignalBlocker blocker(box);
        box->setValue(static_cast<int>(std::lround(fraction * 100.0f)));
    };
    setPercent(m_aoStrength, filters.aoStrength);
    setPercent(m_aoRadius, filters.aoRadius);
    setPercent(m_cavityStrength, filters.cavityStrength);
}

} // namespace cumadh::app
