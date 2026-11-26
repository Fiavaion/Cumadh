// The user guide: where each layout keeps it, the links between its pages, and the guide window
// showing them (app/help/docs_locator.h, help_browser.h; ADR-030).

#include "app/help/docs_locator.h"
#include "app/help/help_browser.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QSet>
#include <QTemporaryDir>
#include <QTextBrowser>
#include <QUrl>

#include <catch2/catch_test_macros.hpp>

using cumadh::app::findDocsDirectory;
using cumadh::app::HelpBrowser;
using cumadh::app::localLinkTargets;

namespace {

const QString kSourceDocs = QStringLiteral(CUMADH_TEST_SOURCE_DOCS_DIR);

bool writeFile(const QString& path, const QByteArray& text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(text) == text.size();
}

QString readFile(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

QStringList guidePages() {
    QStringList pages;
    for (QDirIterator it(kSourceDocs, {QStringLiteral("*.md")}, QDir::Files); it.hasNext();) {
        pages << QFileInfo(it.next()).fileName();
    }
    pages.sort();
    return pages;
}

} // namespace

TEST_CASE("Docs: each install layout's docs folder is found next to the executable", "[docs]") {
    QTemporaryDir root;
    REQUIRE(root.isValid());
    struct Layout {
        const char* executable;
        const char* docs;
    };
    const Layout layouts[] = {
        {"windows", "windows/docs"},
        {"Cumadh.app/Contents/MacOS", "Cumadh.app/Contents/Resources/docs"},
        {"usr/bin", "usr/share/cumadh/docs"},
    };
    for (const Layout& layout : layouts) {
        const QString executable = root.filePath(QLatin1String(layout.executable));
        const QString docs = root.filePath(QLatin1String(layout.docs));
        REQUIRE(QDir().mkpath(executable));
        REQUIRE(writeFile(QDir(docs).filePath(QStringLiteral("index.md")), "# Guide\n"));
        CHECK(QDir(findDocsDirectory(executable, QStringLiteral("fallback"))) == QDir(docs));
    }
    // A docs folder without index.md is not the guide: the fallback is used.
    const QString bare = root.filePath(QStringLiteral("bare"));
    REQUIRE(QDir().mkpath(bare + QStringLiteral("/docs")));
    CHECK(findDocsDirectory(bare, QStringLiteral("fallback")) == QStringLiteral("fallback"));
}

TEST_CASE("Docs: the build tree has the guide beside cumadh", "[docs]") {
    const QString found = findDocsDirectory(QStringLiteral(CUMADH_TEST_EXE_DIR), QStringLiteral("fallback"));
    CHECK(found != QStringLiteral("fallback"));
    CHECK(QFileInfo::exists(QDir(found).filePath(QStringLiteral("hotkeys.md"))));
}

TEST_CASE("Docs: link targets are the guide's own pages", "[docs]") {
    const QString markdown = QStringLiteral(
        "See [Getting started](getting-started.md) and [keys](hotkeys.md#navigation).\n"
        "[Again](getting-started.md), [web](https://example.org/x.md), [mail](mailto:a@b.c),\n"
        "[here](#top), ![picture](images/viewport.png \"The viewport\") and [spaced]( sculpting.md ).\n");
    CHECK(localLinkTargets(markdown) ==
          QStringList{QStringLiteral("getting-started.md"), QStringLiteral("hotkeys.md"),
                      QStringLiteral("images/viewport.png"), QStringLiteral("sculpting.md")});
}

TEST_CASE("Docs: every link in the guide names a file that exists", "[docs]") {
    const QStringList pages = guidePages();
    REQUIRE(pages.contains(QStringLiteral("index.md")));
    for (const QString& page : pages) {
        for (const QString& target : localLinkTargets(readFile(QDir(kSourceDocs).filePath(page)))) {
            INFO(page.toStdString() << " links to " << target.toStdString());
            CHECK(QFileInfo::exists(QDir(kSourceDocs).filePath(target)));
        }
    }
}

TEST_CASE("Docs: every page of the guide is reachable from the index", "[docs]") {
    QSet<QString> reached{QStringLiteral("index.md")};
    QStringList queue{QStringLiteral("index.md")};
    while (!queue.isEmpty()) {
        const QString page = queue.takeFirst();
        for (const QString& target : localLinkTargets(readFile(QDir(kSourceDocs).filePath(page)))) {
            if (target.endsWith(QStringLiteral(".md")) && !reached.contains(target)) {
                reached.insert(target);
                queue << target;
            }
        }
    }
    for (const QString& page : guidePages()) {
        INFO(page.toStdString() << " is not linked from the guide");
        CHECK(reached.contains(page));
    }
}

TEST_CASE("Docs: the guide window shows the index and follows its links", "[docs]") {
    HelpBrowser browser(kSourceDocs);
    browser.showPage(QStringLiteral("index.md"));
    REQUIRE(browser.pageFound());
    CHECK(browser.currentPage() == QStringLiteral("index.md"));
    CHECK(browser.browser()->toPlainText().size() > 200);
    // The front page is headed "Cumadh User Guide": the window says so once (QA 2026-10: "Cumadh User
    // Guide — Cumadh User Guide").
    CHECK(browser.windowTitle() == QStringLiteral("Cumadh User Guide"));
    // The page's first heading names the window (QA 2026-10: Help > Hotkeys said only
    // "Cumadh User Guide").
    browser.showPage(QStringLiteral("hotkeys.md"));
    CHECK(browser.windowTitle() == QStringLiteral("Hotkeys — Cumadh User Guide"));
    browser.showPage(QStringLiteral("index.md"));

    const QStringList links =
        localLinkTargets(readFile(QDir(kSourceDocs).filePath(QStringLiteral("index.md"))));
    REQUIRE(links.size() >= 10);
    for (const QString& link : links) {
        INFO(link.toStdString());
        // As a click on the link does: QTextBrowser resolves it against the page shown.
        browser.showPage(QStringLiteral("index.md"));
        browser.browser()->setSource(browser.browser()->source().resolved(QUrl(link)));
        CHECK(browser.currentPage() == link);
        CHECK(browser.browser()->toPlainText().size() > 200);
    }
    browser.browser()->backward();
    CHECK(browser.currentPage() == QStringLiteral("index.md"));

    browser.showPage(QStringLiteral("no-such-page.md"));
    CHECK_FALSE(browser.pageFound());
    CHECK(browser.browser()->toPlainText().contains(QStringLiteral("no-such-page.md")));
    browser.close();
}
