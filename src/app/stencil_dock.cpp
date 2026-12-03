#include "app/stencil_dock.h"

#include "app/alpha_list.h"
#include "app/alpha_shelf.h"
#include "app/library_view.h"
#include "app/stencil_controller.h"
#include "app/widget_keys.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace cumadh::app {

StencilDock::StencilDock(StencilController* stencil, AlphaShelf* stencils, QWidget* parent)
    : QDockWidget(tr("Stencils"), parent), m_stencil(stencil), m_stencils(stencils) {
    setObjectName(QStringLiteral("dock.stencils"));
    auto* contents = new QWidget(this);

    m_store = new LibraryStore(QStringLiteral("library/stencils"), this);
    m_library = new LibraryView(m_store, tr("Stencils"), contents);
    m_library->setChooseOnClick(true);
    m_add = new QPushButton(tr("Add Images…"), contents);
    m_add->setToolTip(tr("Copy PNG or TIFF images into your stencil folder and list them here"));
    m_library->addBesideSearch(m_add);

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_library, 1);
    setWidget(contents);

    connect(m_library, &LibraryView::chosen, this, &StencilDock::choose);
    connect(m_add, &QPushButton::clicked, this, &StencilDock::addImages);
    connect(m_stencil, &StencilController::changed, this, &StencilDock::sync);
    connect(m_stencils, &AlphaShelf::changed, this, &StencilDock::fillList);
    fillList();
    keepKeysForWidgets(contents);
}

void StencilDock::fillList() {
    m_library->setItems(alphaLibraryItems(*m_stencils, tr("None (no stencil)")));
    sync();
}

void StencilDock::sync() {
    const QString name = m_stencil->name();
    if (name != m_library->inUse()) {
        m_library->setInUse(name);
        if (!m_library->hasCurrent() || m_library->currentName() != name) {
            m_library->setCurrentName(name); // the grid follows the brush, not the cursor's group
        }
    }
}

void StencilDock::choose(const QString& name) { m_stencil->choose(name); }

void StencilDock::addImages() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Stencil Images"), QString(),
                                                            tr("Images (*.png *.tif *.tiff *.exr)"));
    if (files.isEmpty()) {
        return;
    }
    QString error;
    m_stencils->addUserImages(files, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Add Stencil Images"), error);
    }
}

} // namespace cumadh::app
