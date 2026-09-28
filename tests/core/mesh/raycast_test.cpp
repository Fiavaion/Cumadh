// CPU ray-mesh picking (MUDBOX_PARITY §2, tumble on object).

#include "core/mesh/mesh.h"
#include "core/mesh/raycast.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

using Catch::Matchers::WithinAbs;
using cre::Mesh;
using cre::Ray;
using cre::Vec3;

namespace {

// Two unit quads facing +Z, one at z = 0 and one behind it at z = -2.
Mesh twoQuads() {
    Mesh mesh;
    mesh.positions = {{-1, -1, 0},  {1, -1, 0},  {1, 1, 0},  {-1, 1, 0},
                      {-1, -1, -2}, {1, -1, -2}, {1, 1, -2}, {-1, 1, -2}};
    mesh.addFace({0, 1, 2, 3});
    mesh.addFace({4, 5, 6, 7});
    return mesh;
}

} // namespace

TEST_CASE("Raycast finds the nearest face in front of the origin", "[raycast]") {
    const Mesh mesh = twoQuads();
    const auto hit = cre::raycast(mesh, Ray{{0.5f, 0.25f, 5}, {0, 0, -1}});
    REQUIRE(hit);
    CHECK(hit->face == 0);
    CHECK_THAT(hit->distance, WithinAbs(5.0, 1e-6));
    CHECK(hit->point == Vec3{0.5f, 0.25f, 0});
}

TEST_CASE("Raycast sees back faces and ignores what is behind the origin", "[raycast]") {
    const Mesh mesh = twoQuads();
    const auto fromBehind = cre::raycast(mesh, Ray{{0, 0, -1}, {0, 0, 1}}); // between the quads, looking +Z
    REQUIRE(fromBehind);
    CHECK(fromBehind->face == 0);
    CHECK_THAT(fromBehind->distance, WithinAbs(1.0, 1e-6));
}

TEST_CASE("Raycast misses outside the faces and on parallel rays", "[raycast]") {
    const Mesh mesh = twoQuads();
    CHECK_FALSE(cre::raycast(mesh, Ray{{1.5f, 0, 5}, {0, 0, -1}}));
    CHECK_FALSE(cre::raycast(mesh, Ray{{0, 0, 1}, {1, 0, 0}}));
    CHECK_FALSE(cre::raycast(Mesh{}, Ray{{0, 0, 1}, {0, 0, -1}}));
}
