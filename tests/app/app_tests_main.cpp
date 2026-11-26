// cumadh_app_tests' main: Catch2 inside a QApplication, so the help window's widgets can be made
// (they are never shown).

#include <QApplication>

#include <catch2/catch_session.hpp>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
