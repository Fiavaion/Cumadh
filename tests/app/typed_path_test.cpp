// Paths typed or pasted into Cumadh's path fields (src/app/qt_paths.h typedPath; QA 2026-10:
// Windows 11's "Copy as path" puts quotes round the path, and Import Displacement Map refused
// it as "no file"). Used by Import Displacement Map, Export and Extract Texture Maps.

#include "app/qt_paths.h"

#include <QString>

#include <catch2/catch_test_macros.hpp>

using cumadh::app::typedPath;

TEST_CASE("A pasted path loses its surrounding quotes and white space", "[app][paths]") {
    CHECK(typedPath(QStringLiteral("\"C:\\Users\\student\\maps\\mapone.exr\"")) ==
          QStringLiteral("C:\\Users\\student\\maps\\mapone.exr"));
    CHECK(typedPath(QStringLiteral("  \"C:\\maps\\head map.exr\"  \n")) ==
          QStringLiteral("C:\\maps\\head map.exr"));
    CHECK(typedPath(QStringLiteral("'/home/student/maps/head.exr'")) ==
          QStringLiteral("/home/student/maps/head.exr"));
    CHECK(typedPath(QStringLiteral("\" C:\\maps\\head.exr \"")) == QStringLiteral("C:\\maps\\head.exr"));
}

TEST_CASE("A path without surrounding quotes is only trimmed", "[app][paths]") {
    CHECK(typedPath(QStringLiteral("  C:\\maps\\head.exr ")) == QStringLiteral("C:\\maps\\head.exr"));
    CHECK(typedPath(QStringLiteral("/maps/it's.exr")) == QStringLiteral("/maps/it's.exr"));
    // Unmatched quotes are left as typed.
    CHECK(typedPath(QStringLiteral("\"C:\\maps\\head.exr")) == QStringLiteral("\"C:\\maps\\head.exr"));
    CHECK(typedPath(QStringLiteral("\"C:\\maps\\head.exr'")) == QStringLiteral("\"C:\\maps\\head.exr'"));
    CHECK(typedPath(QStringLiteral("\"")) == QStringLiteral("\""));
    CHECK(typedPath(QStringLiteral("\"\"")).isEmpty());
    CHECK(typedPath(QString()).isEmpty());
}
