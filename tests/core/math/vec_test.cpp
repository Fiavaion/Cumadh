#include "core/math/vec.h"
#include "test_printers.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

using cumadh::Vec2;
using cumadh::Vec3;

TEST_CASE("Vec3 arithmetic is component-wise", "[math]") {
    const Vec3 a{1.0f, 2.0f, 3.0f};
    const Vec3 b{4.0f, -5.0f, 0.5f};

    CHECK(a + b == Vec3{5.0f, -3.0f, 3.5f});
    CHECK(a - b == Vec3{-3.0f, 7.0f, 2.5f});
    CHECK(-a == Vec3{-1.0f, -2.0f, -3.0f});
    CHECK(a * 2.0f == Vec3{2.0f, 4.0f, 6.0f});
    CHECK(2.0f * a == a * 2.0f);
    CHECK(a / 2.0f == Vec3{0.5f, 1.0f, 1.5f});

    Vec3 c = a;
    c += b;
    CHECK(c == a + b);
    c -= b;
    CHECK(c == a);
    c *= 3.0f;
    CHECK(c == Vec3{3.0f, 6.0f, 9.0f});
}

TEST_CASE("Vec3 dot and cross products", "[math]") {
    const Vec3 x{1.0f, 0.0f, 0.0f};
    const Vec3 y{0.0f, 1.0f, 0.0f};
    const Vec3 z{0.0f, 0.0f, 1.0f};

    CHECK(dot(x, y) == 0.0f);
    CHECK(dot(Vec3{1.0f, 2.0f, 3.0f}, Vec3{4.0f, 5.0f, 6.0f}) == 32.0f);

    // Right-handed: X x Y = Z, and the product is anti-commutative.
    CHECK(cross(x, y) == z);
    CHECK(cross(y, z) == x);
    CHECK(cross(z, x) == y);
    CHECK(cross(y, x) == -z);

    const Vec3 a{1.0f, 2.0f, 3.0f};
    const Vec3 b{-2.0f, 0.5f, 4.0f};
    const Vec3 n = cross(a, b);
    CHECK(dot(n, a) == Catch::Approx(0.0f).margin(1e-6));
    CHECK(dot(n, b) == Catch::Approx(0.0f).margin(1e-6));
}

TEST_CASE("Vec3 length and normalize", "[math]") {
    CHECK(length(Vec3{3.0f, 4.0f, 0.0f}) == 5.0f);
    CHECK(length(Vec3{2.0f, 3.0f, 6.0f}) == 7.0f);

    const Vec3 n = normalize(Vec3{3.0f, 4.0f, 0.0f});
    CHECK(n.x == Catch::Approx(0.6f));
    CHECK(n.y == Catch::Approx(0.8f));
    CHECK(n.z == 0.0f);
    CHECK(length(n) == Catch::Approx(1.0f));

    // A zero vector has no direction; normalize returns zero rather than NaN.
    CHECK(normalize(Vec3{}) == Vec3{});
}

TEST_CASE("Vec2 arithmetic, dot and length", "[math]") {
    const Vec2 a{1.0f, 2.0f};
    const Vec2 b{3.0f, -1.0f};

    CHECK(a + b == Vec2{4.0f, 1.0f});
    CHECK(a - b == Vec2{-2.0f, 3.0f});
    CHECK(-a == Vec2{-1.0f, -2.0f});
    CHECK(a * 3.0f == Vec2{3.0f, 6.0f});
    CHECK(3.0f * a == a * 3.0f);
    CHECK(b / 2.0f == Vec2{1.5f, -0.5f});
    CHECK(dot(a, b) == 1.0f);
    CHECK(length(Vec2{3.0f, 4.0f}) == 5.0f);
}
