#include "app/objects_dock.h"

#include "app/item_delegate.h"
#include "app/viewport/vulkan_viewport.h"
#include "app/widget_keys.h"
#include "core/scene/scene.h"

#include <QLabel>
#include <QListWidget>
#include <QVBoxLayout>

namespace cumadh::app {

ObjectsDock::ObjectsDock(VulkanViewport* viewport, QWidget* parent)
    : QDockWidget(tr("Objects"), parent), m_viewport(viewport) {
    setObjectName(QStringLiteral("dock.objects"));
    auto* contents = new QWidget(this);

    auto* label = new QLabel(tr("&Objects:"), contents);
    m_list = new QListWidget(contents);
    m_list->setObjectName(QStringLiteral("objects.list"));
    m_list->setAccessibleName(tr("Objects"));
    m_list->setAccessibleDescription(tr("Press Space to show or hide the current object"));
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    installItemDelegate(m_list); // a visible selection and focus frame (item_delegate.h)
    label->setBuddy(m_list);
    connect(m_list, &QListWidget::itemChanged, this, &ObjectsDock::onItemChanged);

    // §7: the current object's level, readable from the keyboard (a Tab stop after the list).
    m_levelLabel = new QLabel(contents);
    m_levelLabel->setObjectName(QStringLiteral("objects.level"));
    m_levelLabel->setAccessibleName(tr("Subdivision level"));
    m_levelLabel->setWordWrap(true);
    makeKeyboardReadable(m_levelLabel);
    connect(m_list, &QListWidget::currentRowChanged, this, &ObjectsDock::currentObjectChanged);

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(label);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_levelLabel);
    setWidget(contents);
    keepKeysForWidgets(contents); // Space toggles the current object, not orthographic view

    connect(m_viewport, &VulkanViewport::sceneChanged, this, &ObjectsDock::rebuild);
    connect(m_viewport, &VulkanViewport::objectVisibilityChanged, this, &ObjectsDock::syncVisibility);
    rebuild();
}

std::optional<std::size_t> ObjectsDock::currentObject() const {
    const int row = m_list->currentRow();
    if (row < 0) {
        return std::nullopt;
    }
    return static_cast<std::size_t>(row);
}

void ObjectsDock::setLevelText(const QString& text) { m_levelLabel->setText(text); }

void ObjectsDock::rebuild() {
    m_syncing = true;
    m_list->clear();
    if (const Scene* scene = m_viewport->scene()) {
        for (const SceneObject& object : scene->objects) {
            auto* item = new QListWidgetItem(QString::fromStdString(object.name), m_list);
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
            item->setCheckState(object.visible ? Qt::Checked : Qt::Unchecked);
        }
    }
    if (m_list->count() > 0) {
        m_list->setCurrentRow(0);
    }
    m_syncing = false;
}

void ObjectsDock::syncVisibility(int index) {
    const Scene* scene = m_viewport->scene();
    QListWidgetItem* item = m_list->item(index);
    if (scene == nullptr || item == nullptr) {
        return;
    }
    m_syncing = true;
    item->setCheckState(scene->objects[static_cast<std::size_t>(index)].visible ? Qt::Checked
                                                                                : Qt::Unchecked);
    m_syncing = false;
}

void ObjectsDock::onItemChanged(QListWidgetItem* item) {
    if (m_syncing) {
        return;
    }
    // §11 visibility: hiding an object takes it out of the picture, framing and picking.
    m_viewport->setObjectVisible(static_cast<std::size_t>(m_list->row(item)),
                                 item->checkState() == Qt::Checked);
}

} // namespace cumadh::app
