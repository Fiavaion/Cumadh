#pragma once

// Where the user guide (docs/user/*.md) is, and the links between its pages (ADR-030).
//
// The guide is plain Markdown, shown in the app by HelpBrowser through Qt's own Markdown
// support, and installed beside the assets in each layout (cmake/CreInstall.cmake):
//
//   Windows, every build tree   <exe folder>/docs
//   macOS                       Cre.app/Contents/Resources/docs   (../Resources/docs)
//   Linux                       <prefix>/share/cre/docs           (../share/cre/docs)
//
// as defaultAssetsDirectory() (alpha_shelf.h) finds the assets, with the source tree's
// docs/user as the fallback for a build run in place.

#include <QString>
#include <QStringList>

namespace cre::app {

// The guide's front page, in the docs folder.
inline constexpr const char* kGuideIndexPage = "index.md";
// The hotkey cheat sheet (generated: hotkey_sheet.h).
inline constexpr const char* kHotkeysPage = "hotkeys.md";

// The first of the layouts above, relative to `executableDir`, that holds index.md;
// else `fallbackDir` (normally the source tree's docs/user).
QString findDocsDirectory(const QString& executableDir, const QString& fallbackDir);

// findDocsDirectory for the running executable.
QString defaultDocsDirectory();

// The targets of the Markdown links in `markdown` that name a page of the guide: relative
// paths, without a "#section" part. Web (scheme:) links and links within the page (#...)
// are left out. In order of appearance, each once.
QStringList localLinkTargets(const QString& markdown);

} // namespace cre::app
