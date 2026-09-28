#pragma once

// File > Import options for formats that can hold several objects (FBX): whether to
// combine them into one mesh (MUDBOX_PARITY §12 "Import ... options"; §11 multiple
// meshes). Shown after the file is chosen, so the platform's own file dialog is kept
// (a checkbox inside QFileDialog needs Qt's non-native dialog, which loses the
// system dialog's screen-reader support, recent places and keyboard conventions).

#include <QDialog>

class QCheckBox;

namespace cre::app {

class ImportOptionsDialog final : public QDialog {
    Q_OBJECT

  public:
    // `fileName` is shown to the user; `combine` is the initial choice (the last one).
    ImportOptionsDialog(const QString& fileName, bool combine, QWidget* parent);

    bool combineObjects() const;
    QCheckBox* combineCheckBox() const { return m_combine; }

  private:
    QCheckBox* m_combine = nullptr;
};

} // namespace cre::app
