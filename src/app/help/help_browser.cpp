#include "app/help/help_browser.h"

#include "app/help/docs_locator.h"

#include <QDir>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPushButton>
#include <QTextBlock>
#include <QTextBrowser>
#include <QTextDocument>
#include <QUrl>
#include <QVBoxLayout>

#include <utility>

namespace cumadh::app {

HelpBrowser::HelpBrowser(QString docsDirectory, QWidget* parent)
    : QWidget(parent, Qt::Window), m_docsDirectory(std::move(docsDirectory)) {
    setObjectName(QStringLiteral("help.window"));
    setAccessibleName(tr("User guide"));
    m_back = new QPushButton(tr("Back"), this);
    m_back->setObjectName(QStringLiteral("help.back"));
    m_back->setToolTip(tr("The page shown before this one (Alt+Left)"));
    m_forward = new QPushButton(tr("Forward"), this);
    m_forward->setObjectName(QStringLiteral("help.forward"));
    m_forward->setToolTip(tr("The page you went back from (Alt+Right)"));
    m_contents = new QPushButton(tr("Contents"), this);
    m_contents->setObjectName(QStringLiteral("help.contents"));
    m_contents->setToolTip(tr("The guide's front page"));
    m_browser = new QTextBrowser(this);
    m_browser->setObjectName(QStringLiteral("help.page"));
    m_browser->setAccessibleName(tr("Guide page"));
    m_browser->setAccessibleDescription(tr("Tab moves between links; Enter follows one"));
    m_browser->setOpenExternalLinks(true); // web links go to the system's browser
    m_browser->setSearchPaths({m_docsDirectory});
    m_back->setEnabled(false);
    m_forward->setEnabled(false);

    auto* buttons = new QHBoxLayout;
    buttons->addWidget(m_back);
    buttons->addWidget(m_forward);
    buttons->addWidget(m_contents);
    buttons->addStretch(1);
    auto* layout = new QVBoxLayout(this);
    layout->addLayout(buttons);
    layout->addWidget(m_browser, 1);
    setTabOrder(m_back, m_forward);
    setTabOrder(m_forward, m_contents);
    setTabOrder(m_contents, m_browser);

    connect(m_back, &QPushButton::clicked, m_browser, &QTextBrowser::backward);
    connect(m_forward, &QPushButton::clicked, m_browser, &QTextBrowser::forward);
    connect(m_contents, &QPushButton::clicked, this, [this] { showPage(QLatin1String(kGuideIndexPage)); });
    connect(m_browser, &QTextBrowser::backwardAvailable, m_back, &QPushButton::setEnabled);
    connect(m_browser, &QTextBrowser::forwardAvailable, m_forward, &QPushButton::setEnabled);
    connect(m_browser, &QTextBrowser::sourceChanged, this, &HelpBrowser::updateTitle);

    // Wide enough for the hotkey table; in logical pixels, so it scales with the display.
    // With its frame it fits a 1280×720 screen (1920×1080 at 150 %, dialog_fit_checks.h).
    resize(760, 640);
    updateTitle();
}

void HelpBrowser::showPage(const QString& page) {
    const QString path = QDir(m_docsDirectory).filePath(page);
    m_found = QFileInfo(path).isFile();
    if (m_found) {
        // .md: QTextBrowser reads it as Markdown, and links resolve against its folder.
        m_browser->setSource(QUrl::fromLocalFile(path), QTextDocument::MarkdownResource);
    } else {
        m_browser->setPlainText(tr("The user guide page %1 was not found in %2. The guide is installed "
                                   "with Cumadh; reinstalling Cumadh puts it back.")
                                    .arg(page, QDir::toNativeSeparators(m_docsDirectory)));
    }
    updateTitle();
    show();
    raise();
    activateWindow();
    m_browser->setFocus(Qt::OtherFocusReason);
}

QString HelpBrowser::currentPage() const {
    const QUrl source = m_browser->source();
    if (!source.isLocalFile()) {
        return {};
    }
    return QDir(m_docsDirectory).relativeFilePath(source.toLocalFile());
}

void HelpBrowser::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Escape && event->modifiers() == Qt::NoModifier) {
        close();
        return;
    }
    QWidget::keyPressEvent(event);
}

void HelpBrowser::updateTitle() {
    // A Markdown page has no title of its own (documentTitle() is empty): its first
    // heading is the title.
    QString title = m_browser->documentTitle();
    for (QTextBlock block = m_browser->document()->begin(); title.isEmpty() && block.isValid();
         block = block.next()) {
        if (block.blockFormat().headingLevel() > 0) {
            title = block.text().trimmed();
        }
    }
    //: The user guide window's title
    const QString guideTitle = tr("Cumadh User Guide");
    // The guide's front page is headed with the guide's own name (in English, TD-041): the
    // window says it once, not "Cumadh User Guide — Cumadh User Guide" (QA 2026-10).
    if (title.isEmpty() || title.compare(guideTitle, Qt::CaseInsensitive) == 0 ||
        title.compare(QStringLiteral("Cumadh User Guide"), Qt::CaseInsensitive) == 0) {
        setWindowTitle(guideTitle);
    } else {
        //: The user guide window's title; %1 the page's title, from its first heading
        setWindowTitle(tr("%1 — Cumadh User Guide").arg(title));
    }
}

} // namespace cumadh::app
