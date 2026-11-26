#include "app/import_options_dialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

namespace cumadh::app {

ImportOptionsDialog::ImportOptionsDialog(const QString& fileName, bool combine, QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(tr("Import Options"));
    setObjectName(QStringLiteral("dialog.importOptions"));

    auto* explanation =
        new QLabel(tr("%1 can contain several meshes. Each can become its own object in the Objects "
                      "panel, or all of them can be combined into one mesh.")
                       .arg(fileName),
                   this);
    explanation->setWordWrap(true);

    m_combine = new QCheckBox(tr("&Combine into one mesh"), this);
    m_combine->setObjectName(QStringLiteral("import.combineObjects"));
    m_combine->setChecked(combine);
    m_combine->setAccessibleDescription(
        tr("When checked, every mesh in the file is merged into a single object named after the file"));

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText(tr("&Import"));
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout(this);
    layout->addWidget(explanation);
    layout->addWidget(m_combine);
    layout->addWidget(buttons);
    m_combine->setFocus(); // Space toggles it, Enter imports, Esc cancels
}

bool ImportOptionsDialog::combineObjects() const { return m_combine->isChecked(); }

} // namespace cumadh::app
