#include "app/stamp_dock.h"

#include "app/alpha_list.h"
#include "app/alpha_shelf.h"
#include "app/stroke_controller.h"
#include "app/widget_keys.h"

#include <QFileDialog>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

namespace cumadh::app {

StampDock::StampDock(StrokeController* strokes, AlphaShelf* stamps, QWidget* parent)
    : QDockWidget(tr("Stamps"), parent), m_strokes(strokes), m_stamps(stamps) {
    setObjectName(QStringLiteral("dock.stamps"));
    auto* contents = new QWidget(this);

    m_list = makeAlphaList(contents, tr("Stamps"));
    m_add = new QPushButton(tr("Add Images…"), contents);
    m_add->setToolTip(tr("Copy PNG or TIFF images into your stamp folder and list them here"));

    auto* layout = new QVBoxLayout(contents);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_add);
    setWidget(contents);

    connect(m_list, &QListWidget::currentRowChanged, this, &StampDock::chooseRow);
    connect(m_add, &QPushButton::clicked, this, &StampDock::addImages);
    connect(m_strokes, &StrokeController::settingsChanged, this, &StampDock::sync);
    connect(m_stamps, &AlphaShelf::changed, this, &StampDock::fillList);
    fillList();
    keepKeysForWidgets(contents);
}

void StampDock::fillList() {
    fillAlphaList(m_list, *m_stamps, tr("None (no stamp)"));
    sync();
}

void StampDock::sync() {
    const sculpt::StampOptions& stamp = m_strokes->activePreset().stamp;
    const QSignalBlocker blocker(m_list);
    selectAlphaRow(m_list, stamp.enabled ? QString::fromStdString(stamp.image) : QString());
}

void StampDock::chooseRow(int row) {
    sculpt::StampOptions stamp = m_strokes->activePreset().stamp;
    const QString name = alphaNameAt(m_list, row);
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
