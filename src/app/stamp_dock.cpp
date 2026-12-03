#include "app/stamp_dock.h"

#include "app/alpha_list.h"
#include "app/alpha_shelf.h"
#include "app/library_view.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QFileDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

namespace cumadh::app {

StampDock::StampDock(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent)
    : QDockWidget(tr("Stamps"), parent), m_strokes(strokes), m_stamps(stamps) {
    setObjectName(QStringLiteral("dock.stamps"));
    auto* contents = new QWidget(this);

    m_store = new LibraryStore(QStringLiteral("library/stamps"), this);
    m_library = new LibraryView(m_store, tr("Stamps"), contents);
    m_library->setChooseOnClick(true);
    m_add = new QPushButton(tr("Add Images…"), contents);
    m_add->setToolTip(tr("Copy PNG or TIFF images into your stamp folder and list them here"));
    m_library->addBesideSearch(m_add);

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_library, 1);
    setWidget(contents);

    connect(m_library, &LibraryView::chosen, this, &StampDock::choose);
    connect(m_add, &QPushButton::clicked, this, &StampDock::addImages);
    connect(m_strokes, &StrokeController::settingsChanged, this, &StampDock::sync);
    connect(m_stamps, &AlphaShelf::changed, this, &StampDock::fillList);
    fillList();
    keepKeysForWidgets(contents);
}

void StampDock::fillList() {
    m_library->setItems(alphaLibraryItems(*m_stamps, tr("None (no stamp)")));
    sync();
}

void StampDock::sync() {
    const sculpt::StampOptions& stamp = m_strokes->activePreset().stamp;
    const QString name = stamp.enabled ? QString::fromStdString(stamp.image) : QString();
    if (name != m_library->inUse()) {
        m_library->setInUse(name);
        if (!m_library->hasCurrent() || m_library->currentName() != name) {
            m_library->setCurrentName(name); // the grid follows the brush, not the cursor's group
        }
    }
}

void StampDock::choose(const QString& name) {
    sculpt::StampOptions stamp = m_strokes->activePreset().stamp;
    stamp.enabled = !name.isEmpty(); // §3 Use Stamp
    if (stamp.enabled) {
        stamp.image = name.toStdString();
    }
    m_strokes->setStamp(stamp);
}

void StampDock::addImages() {
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Add Stamp Images"), QString(),
                                                            tr("Images (*.png *.tif *.tiff *.exr)"));
    if (files.isEmpty()) {
        return;
    }
    QString error;
    m_stamps->addUserImages(files, &error);
    if (!error.isEmpty()) {
        QMessageBox::warning(this, tr("Add Stamp Images"), error);
    }
}

} // namespace cumadh::app
