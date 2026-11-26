#include "app/camera_dock.h"

#include "app/item_delegate.h"
#include "app/length_spin_box.h"
#include "app/scroll_focus.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/widget_keys.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace cumadh::app {
namespace {

constexpr double kDegreesPerRadian = 180.0 / 3.14159265358979323846;

QDoubleSpinBox* makeSpinBox(QWidget* parent, double minimum, double maximum, int decimals,
                            const QString& suffix) {
    auto* box = new QDoubleSpinBox(parent);
    box->setRange(minimum, maximum);
    box->setDecimals(decimals);
    box->setSuffix(suffix);
    box->setKeyboardTracking(false); // apply when typing is finished, not per digit
    return box;
}

} // namespace

CameraDock::CameraDock(VulkanViewport* viewport, QWidget* parent)
    : QDockWidget(tr("Camera"), parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("dock.camera"));
    auto* contents = new QWidget(this);

    // §2: field of view and clipping editable in camera properties.
    m_fieldOfView = makeSpinBox(contents, 5.0, 150.0, 1, tr("°"));
    // Lengths, in Preferences > General's units (length_units.h).
    m_nearClip = new LengthSpinBox(0.0001, 1.0e6, 4, contents);
    m_farClip = new LengthSpinBox(0.001, 1.0e9, 2, contents);
    m_nearClip->setKeyboardTracking(false);
    m_farClip->setKeyboardTracking(false);
    m_fieldOfView->setObjectName(QStringLiteral("camera.fieldOfView"));
    m_nearClip->setObjectName(QStringLiteral("camera.nearClip"));
    m_farClip->setObjectName(QStringLiteral("camera.farClip"));
    m_fieldOfView->setAccessibleName(tr("Field of view in degrees"));
    m_nearClip->setAccessibleName(tr("Near clipping plane distance"));
    m_farClip->setAccessibleName(tr("Far clipping plane distance"));
    m_nearClip->setToolTip(tr("Framing (F, A) sets the clipping planes to suit the model"));
    m_farClip->setToolTip(m_nearClip->toolTip());
    auto* form = new QFormLayout;
    form->addRow(tr("F&ield of view:"), m_fieldOfView); // Alt+F is the File menu
    form->addRow(tr("&Near clip:"), m_nearClip);
    form->addRow(tr("F&ar clip:"), m_farClip);
    // Each box writes back only its own value: the boxes round (near clip to four
    // decimals), so writing all three would change the planes on every FOV edit.
    connect(m_fieldOfView, &QDoubleSpinBox::valueChanged, this, [this](double degrees) {
        applyToCamera([degrees](Camera& camera) {
            camera.fieldOfViewY = static_cast<float>(degrees / kDegreesPerRadian);
        });
    });
    connect(m_nearClip, &LengthSpinBox::lengthChanged, this, [this](double nearClip) {
        applyToCamera([nearClip](Camera& camera) {
            camera.nearClip = static_cast<float>(nearClip);
            camera.farClip = std::max(camera.farClip, camera.nearClip * 2.0f);
        });
    });
    connect(m_farClip, &LengthSpinBox::lengthChanged, this, [this](double farClip) {
        applyToCamera([farClip](Camera& camera) {
            camera.farClip = std::max(static_cast<float>(farClip), camera.nearClip * 2.0f);
        });
    });

    // §2: camera bookmarks panel.
    auto* bookmarksLabel = new QLabel(tr("&Bookmarks:"), contents);
    m_bookmarks = new QListWidget(contents);
    m_bookmarks->setAccessibleName(tr("Camera bookmarks"));
    m_bookmarks->setAccessibleDescription(tr("Press Enter to recall the selected bookmark"));
    bookmarksLabel->setBuddy(m_bookmarks);
    installItemDelegate(m_bookmarks); // a visible selection and focus frame (item_delegate.h)
    m_store = new QPushButton(tr("&Store"), contents);
    m_recall = new QPushButton(tr("&Recall"), contents);
    m_store->setToolTip(tr("Save the current view in the selected bookmark"));
    m_recall->setToolTip(tr("Return to the view saved in the selected bookmark"));
    connect(m_store, &QPushButton::clicked, this, [this] {
        if (const int slot = selectedSlot(); slot != 0) {
            m_viewport->storeBookmark(slot);
        }
    });
    connect(m_recall, &QPushButton::clicked, this, [this] {
        if (const int slot = selectedSlot(); slot != 0) {
            m_viewport->recallBookmark(slot);
        }
    });
    connect(m_bookmarks, &QListWidget::itemActivated, m_recall, &QPushButton::click);
    connect(m_bookmarks, &QListWidget::currentRowChanged, this, &CameraDock::refreshBookmarks);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_store);
    buttons->addWidget(m_recall);
    auto* layout = new QVBoxLayout(contents);
    layout->addLayout(form);
    layout->addWidget(bookmarksLabel);
    layout->addWidget(m_bookmarks, 1);
    layout->addLayout(buttons);
    setWidget(scrollingPanel(contents)); // narrow windows: scrolls, not as wide as its spin boxes
    keepKeysForWidgets(contents);

    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        m_bookmarks->addItem(QString());
    }
    m_bookmarks->setCurrentRow(0);
    connect(m_viewport, &VulkanViewport::cameraChanged, this, &CameraDock::syncFromCamera);
    connect(m_viewport, &VulkanViewport::bookmarksChanged, this, &CameraDock::refreshBookmarks);
    syncFromCamera();
    refreshBookmarks();
}

void CameraDock::syncFromCamera() {
    const Camera& camera = m_viewport->camera();
    m_syncing = true;
    m_fieldOfView->setValue(camera.fieldOfViewY * kDegreesPerRadian);
    m_nearClip->setLength(camera.nearClip);
    m_farClip->setLength(camera.farClip);
    m_syncing = false;
}

void CameraDock::applyToCamera(const std::function<void(Camera&)>& change) {
    if (m_syncing) {
        return;
    }
    change(m_viewport->camera());
    m_viewport->notifyCameraChanged();
}

void CameraDock::refreshBookmarks() {
    const CameraBookmarks& bookmarks = m_viewport->bookmarks();
    for (int slot = 1; slot <= CameraBookmarks::kCount; ++slot) {
        m_bookmarks->item(slot - 1)->setText(bookmarks.isStored(slot) ? tr("%1: stored").arg(slot)
                                                                      : tr("%1: empty").arg(slot));
    }
    const int slot = selectedSlot();
    m_store->setEnabled(slot != 0);
    m_recall->setEnabled(slot != 0 && bookmarks.isStored(slot));
}

int CameraDock::selectedSlot() const {
    const int row = m_bookmarks->currentRow();
    return row >= 0 ? row + 1 : 0;
}

} // namespace cumadh::app
