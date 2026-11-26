// The interface and the user guide are written in British English (Cumadh is made in Ireland
// for Irish and UK students; QA 2026-10: the Stamps panel said "Randomize"). Every tr()
// string, as lupdate collected it in translations/cumadh_en.ts, and every page of docs/user
// is checked for the American spellings that turn up in interface text. Identifiers, file
// format keys and API names are not interface text and are not checked.

#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QString>
#include <QStringList>
#include <QXmlStreamReader>

#include <catch2/catch_test_macros.hpp>

namespace {

// American spellings: -ize/-yze verbs and their forms (but not size, prize, seize), and the
// -or/-er/-og words with a British -our/-re/-ogue form. Matched case-insensitively.
const QRegularExpression kAmerican(
    QStringLiteral(
        R"(\b(\w*(?<![sS])(?<!pr)(?<!sei)(?<!ma)iz(e|es|ed|ing|ation|ations|er|ers)|\w*yz(e|es|ed|ing))"
        R"(|colors?|colored|coloring|centers?|centered|gray|grays|behaviors?|favorites?|honor\w*)"
        R"(|neighbors?|neighborhood|catalog|analog|fibers?|canceled|canceling|labeled|labeling)"
        R"(|modeled|modeling|traveled|artifacts?|meters?|centimeters?|millimeters?|defense)\b)"),
    QRegularExpression::CaseInsensitiveOption);

const QStringList kAllowed = {QStringLiteral("size"), QStringLiteral("sizes"), QStringLiteral("resize"),
                              QStringLiteral("resized"), QStringLiteral("resizing")};

QStringList americanWords(const QString& text) {
    QStringList found;
    for (QRegularExpressionMatchIterator it = kAmerican.globalMatch(text); it.hasNext();) {
        const QString word = it.next().captured(0);
        if (!kAllowed.contains(word.toLower())) {
            found << word;
        }
    }
    return found;
}

} // namespace

TEST_CASE("Interface strings use British spelling", "[app][i18n]") {
    QFile file(QStringLiteral(CUMADH_TEST_TS_FILE));
    REQUIRE(file.open(QIODevice::ReadOnly));
    QXmlStreamReader xml(&file);
    int sources = 0;
    QString source;
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name() == QLatin1String("source")) {
            source = xml.readElementText();
        } else if (xml.isStartElement() && xml.name() == QLatin1String("translation")) {
            const QString type = xml.attributes().value(QLatin1String("type")).toString();
            if (type == QLatin1String("vanished") || type == QLatin1String("obsolete")) {
                continue; // no longer in the code
            }
            ++sources;
            INFO(source.toStdString());
            CHECK(americanWords(source).isEmpty());
        }
    }
    REQUIRE_FALSE(xml.hasError());
    CHECK(sources > 1000); // the whole interface was read
}

TEST_CASE("The user guide uses British spelling", "[app][i18n][docs]") {
    const QDir docs(QStringLiteral(CUMADH_TEST_SOURCE_DOCS_DIR));
    const QStringList pages = docs.entryList({QStringLiteral("*.md")}, QDir::Files);
    REQUIRE(pages.size() >= 10);
    for (const QString& page : pages) {
        QFile file(docs.filePath(page));
        REQUIRE(file.open(QIODevice::ReadOnly));
        const QStringList lines = QString::fromUtf8(file.readAll()).split(QLatin1Char('\n'));
        for (qsizetype i = 0; i < lines.size(); ++i) {
            INFO(page.toStdString() << ":" << i + 1 << ": " << lines[i].toStdString());
            CHECK(americanWords(lines[i]).isEmpty());
        }
    }
}

TEST_CASE("The spelling check finds American forms and passes British ones", "[app][i18n]") {
    CHECK(americanWords(QStringLiteral("Randomize rotation")) == QStringList{QStringLiteral("Randomize")});
    CHECK(americanWords(QStringLiteral("The center color is gray")).size() == 3);
    CHECK(americanWords(QStringLiteral("Randomise the colour; brush size; centre; grey")).isEmpty());
    CHECK(americanWords(QStringLiteral("Analyze the normalized map")).size() == 2);
}
