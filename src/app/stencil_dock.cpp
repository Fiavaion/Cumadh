#include "app/stencil_dock.h"

#include "app/alpha_list.h"
#include "app/alpha_shelf.h"
#include "app/stencil_controller.h"
#include "app/widget_keys.h"

#include <QFileDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace cumadh::app {

StencilDock::StencilDock(StencilController* stencil, AlphaShelf* stencils, QWidget* parent)
    : QDockWidget(tr("Stencils"), parent), m_stencil(stencil), m_stencils(stencils) {
    setObjectName(QStringLiteral("dock.stencils"));
    auto* contents = new QWidget(this);

    m_list = makeAlphaList(contents, tr("Stencils"));
    m_add = new QPushButton(tr("Add Images…"), contents);
    m_add->setToolTip(tr("Copy PNG or TIFF images into your stencil folder and list them here"));

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_add);
    setWidget(contents);

    connect(m_list, &QListWidget::currentRowChanged, this,
            [this](int row) { m_stencil->choose(alphaNameAt(m_list, row)); });
    connect(m_add, &QPushButton::clicked, this, &StencilDock::addImages);
    connect(m_stencil, &StencilController::changed, this, &StencilDock::sync);
    connect(m_stencils, &AlphaShelf::changed, this, &StencilDock::fillList);
    fillList();
    keepKeysForWidgets(contents);
}

void StencilDock::fillList() {
    fillAlphaList(m_list, *m_stencils, tr("None (no stencil)"));
    sync();
}

void StencilDock::sync() {
    const QSignalBlocker blocker(m_list);
    selectAlphaRow(m_list, m_stencil->name());
}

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
