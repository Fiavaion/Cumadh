// Camera: view/projection conventions, framing and the navigation primitives.

#include "core/math/bounds.h"
#include "core/math/mat4.h"
#include "core/scene/camera.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <limits>

using Catch::Matchers::WithinAbs;
using cumadh::Aabb;
using cumadh::Camera;
using cumadh::Mat4;
using cumadh::ProjectionMode;
using cumadh::Vec3;
using cumadh::Vec4;
using cumadh::ViewAxis;

namespace {

constexpr float kDegrees = 3.14159265359f / 180.0f;

void checkVec(Vec3 actual, Vec3 expected, double tolerance = 1e-5) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, tolerance));
    CHECK_THAT(actual.y, WithinAbs(expected.y, tolerance));
    CHECK_THAT(actual.z, WithinAbs(expected.z, tolerance));
}

Aabb box(Vec3 min, Vec3 max) {
    Aabb b;
    b.extend(min);
    b.extend(max);
    return b;
}

Camera tiltedCamera() {
    Camera camera;
    camera.focus = {1, 2, 3};
    camera.pivot = camera.focus; // as after framing
    camera.distance = 7;
    camera.yaw = 30 * kDegrees;
    camera.pitch = -20 * kDegrees;
    return camera;
}

} // namespace

TEST_CASE("Mat4: identity, product and point transform", "[math][mat4]") {
    Mat4 translate = Mat4::identity();
    translate.at(0, 3) = 5; // column-major: translation lives in the last column
    CHECK(translate.m[12] == 5.0f);
    Mat4 scale = Mat4::identity();
    scale.at(1, 1) = 2;
    // Scale first, then translate.
    checkVec(cumadh::transformPoint(translate * scale, {1, 1, 1}), {6, 2, 1});
    CHECK(Mat4::identity() * translate == translate);
    const Vec4 v = translate * Vec4{1, 0, 0, 0}; // directions ignore translation
    CHECK(v == Vec4{1, 0, 0, 0});
}

TEST_CASE("Bounds: empty, extend, centre and radius", "[math][bounds]") {
    Aabb b;
    CHECK(b.empty());
    b.extend({-1, 0, 0});
    CHECK_FALSE(b.empty());
    b.extend({1, 2, 2});
    checkVec(b.center(), {0, 1, 1});
    checkVec(b.size(), {2, 2, 2});
    CHECK_THAT(b.radius(), WithinAbs(std::sqrt(3.0), 1e-6));
    const Vec3 points[] = {{3, 0, 0}, {-3, 1, 0}};
    CHECK(cumadh::boundsOf(points).max == Vec3{3, 1, 0});
}

TEST_CASE("Camera: axes form a right-handed orthonormal frame", "[camera]") {
    const Camera camera = tiltedCamera();
    const Vec3 f = camera.forward();
    const Vec3 r = camera.right();
    const Vec3 u = camera.up();
    CHECK_THAT(cumadh::length(f), WithinAbs(1.0, 1e-6));
    CHECK_THAT(cumadh::length(r), WithinAbs(1.0, 1e-6));
    CHECK_THAT(cumadh::length(u), WithinAbs(1.0, 1e-6));
    CHECK_THAT(cumadh::dot(f, r), WithinAbs(0.0, 1e-6));
    CHECK_THAT(cumadh::dot(f, u), WithinAbs(0.0, 1e-6));
    checkVec(cumadh::cross(r, u), -f); // right x up = back
    CHECK(f.y < 0.0f);                 // negative pitch looks down
}

TEST_CASE("Camera: default front view looks along -Z from +Z", "[camera]") {
    Camera camera;
    checkVec(camera.forward(), {0, 0, -1});
    checkVec(camera.eye(), {0, 0, 5});
}

TEST_CASE("Camera: view matrix puts the eye at the origin and the focus ahead", "[camera]") {
    const Camera camera = tiltedCamera();
    const Mat4 view = camera.viewMatrix();
    checkVec(cumadh::transformPoint(view, camera.eye()), {0, 0, 0});
    checkVec(cumadh::transformPoint(view, camera.focus), {0, 0, -7});
    checkVec(cumadh::transformPoint(view, camera.focus + camera.up()), {0, 1, -7});
    checkVec(cumadh::transformPoint(view, camera.focus + camera.right()), {1, 0, -7});
}

TEST_CASE("Camera: perspective uses Vulkan clip space with reversed depth", "[camera]") {
    Camera camera;
    camera.nearClip = 0.5f;
    camera.farClip = 50.0f;
    const Mat4 proj = camera.projectionMatrix(2.0f);

    checkVec(cumadh::transformPoint(proj, {0, 0, -0.5f}), {0, 0, 1});  // near -> depth 1
    checkVec(cumadh::transformPoint(proj, {0, 0, -50.0f}), {0, 0, 0}); // far  -> depth 0
    // A point on the top edge of the view: +Y view space maps to -1 (top) in Vulkan.
    const float t = std::tan(camera.fieldOfViewY * 0.5f);
    CHECK_THAT(cumadh::transformPoint(proj, {0, t * 10, -10}).y, WithinAbs(-1.0, 1e-5));
    // The right edge at aspect 2 is twice as far out as the top edge.
    CHECK_THAT(cumadh::transformPoint(proj, {2 * t * 10, 0, -10}).x, WithinAbs(1.0, 1e-5));
    // Nearer points get larger depth.
    CHECK(cumadh::transformPoint(proj, {0, 0, -1}).z > cumadh::transformPoint(proj, {0, 0, -2}).z);
}

TEST_CASE("Camera: orthographic keeps the focus-plane size and never clips near the eye", "[camera]") {
    Camera camera;
    camera.distance = 10;
    camera.farClip = 100;
    const Mat4 persp = camera.projectionMatrix(1.5f);
    camera.projection = ProjectionMode::Orthographic;
    const Mat4 ortho = camera.projectionMatrix(1.5f);

    // A point on the focus plane lands on the same pixel in both projections.
    const Vec3 onFocusPlane{2.0f, -1.5f, -10.0f};
    const Vec3 a = cumadh::transformPoint(persp, onFocusPlane);
    const Vec3 b = cumadh::transformPoint(ortho, onFocusPlane);
    CHECK_THAT(a.x, WithinAbs(b.x, 1e-5));
    CHECK_THAT(a.y, WithinAbs(b.y, 1e-5));

    // Points behind the eye are still inside the depth range, and depth is reversed.
    const float behind = cumadh::transformPoint(ortho, {0, 0, 5}).z;
    const float ahead = cumadh::transformPoint(ortho, {0, 0, -5}).z;
    CHECK(behind < 1.0f);
    CHECK(ahead > 0.0f);
    CHECK(behind > ahead);
    // Size does not depend on depth in orthographic.
    CHECK_THAT(cumadh::transformPoint(ortho, {1, 0, -1}).x,
               WithinAbs(cumadh::transformPoint(ortho, {1, 0, -90}).x, 1e-6));
}

TEST_CASE("Camera: frame fits the whole box in view", "[camera]") {
    for (const float aspect : {0.5f, 1.0f, 2.5f}) {
        Camera camera = tiltedCamera();
        const Aabb b = box({-3, 0, -1}, {5, 2, 1});
        camera.pivot = {9, 9, 9}; // a pivot picked earlier
        camera.frame(b, aspect);
        checkVec(camera.focus, b.center());
        checkVec(camera.pivot, b.center()); // §2: framing resets the tumble pivot
        CHECK(camera.nearClip < camera.distance - b.radius());
        CHECK(camera.farClip > camera.distance + b.radius());

        const Mat4 viewProj = camera.viewProjection(aspect);
        for (int corner = 0; corner < 8; ++corner) {
            const Vec3 p{(corner & 1) ? b.max.x : b.min.x, (corner & 2) ? b.max.y : b.min.y,
                         (corner & 4) ? b.max.z : b.min.z};
            const Vec3 ndc = cumadh::transformPoint(viewProj, p);
            CHECK(std::abs(ndc.x) <= 1.0f);
            CHECK(std::abs(ndc.y) <= 1.0f);
            CHECK(ndc.z > 0.0f);
            CHECK(ndc.z < 1.0f);
        }
    }
}

TEST_CASE("Camera: zooming far out keeps the framed model in front of the far plane", "[camera]") {
    // TD-005: framing put far at 1000 radii and 56 wheel notches out (0.9 per notch) put the
    // model beyond it, so it disappeared.
    for (const ProjectionMode mode : {ProjectionMode::Perspective, ProjectionMode::Orthographic}) {
        Camera camera = tiltedCamera();
        camera.projection = mode;
        const Aabb b = box({-1, -1, -1}, {1, 1, 1});
        camera.frame(b, 1.0f);
        for (int notch = 0; notch < 200; ++notch) {
            camera.dolly(1.0f / 0.9f);
            const Vec3 ndc = cumadh::transformPoint(camera.viewProjection(1.0f), b.center());
            INFO("notch " << notch + 1);
            REQUIRE(camera.farClip > camera.distance + b.radius());
            REQUIRE(ndc.z > 0.0f); // reversed depth: 0 is the far plane
        }
        const float far = camera.farClip;
        camera.dolly(0.01f); // zooming in again keeps it
        CHECK(camera.farClip == far);
    }
}

TEST_CASE("Camera: frame of an empty or point box still gives a usable view", "[camera]") {
    Camera camera;
    camera.frame(Aabb{}, 1.0f);
    checkVec(camera.focus, {0, 0, 0});
    CHECK(camera.distance > 1.0f);

    Aabb point;
    point.extend({4, 4, 4});
    camera.frame(point, 1.0f);
    checkVec(camera.focus, {4, 4, 4});
    CHECK(camera.distance > 0.0f);
    CHECK(camera.nearClip > 0.0f);
}

TEST_CASE("Camera: frame of a non-finite box falls back to a usable view", "[camera]") {
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float big = std::numeric_limits<float>::max();
    Aabb withInfinity;
    withInfinity.extend({0, 0, 0});
    withInfinity.extend({inf, 1, 1});
    Aabb withNan; // set directly: extend() drops NaN through its comparisons
    withNan.min = {0, 0, 0};
    withNan.max = {1, nan, 1};
    Aabb nearTheLimit; // finite, but its size overflows a float
    nearTheLimit.extend({-big, -big, -big});
    nearTheLimit.extend({big, big, big});
    for (const Aabb& box : {withInfinity, withNan, nearTheLimit}) {
        Camera camera;
        camera.frame(box, 1.5f);
        checkVec(camera.focus, {0, 0, 0});
        CHECK(std::isfinite(camera.distance));
        CHECK(camera.distance > 0.0f);
        CHECK(std::isfinite(camera.nearClip));
        CHECK(std::isfinite(camera.farClip));
        const Mat4 m = camera.viewProjection(1.5f);
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                CHECK(std::isfinite(m.at(row, column)));
            }
        }
    }
}

TEST_CASE("Camera: orbit about a pivot off the focus keeps its view-space position", "[camera]") {
    for (const ProjectionMode mode : {ProjectionMode::Perspective, ProjectionMode::Orthographic}) {
        Camera camera = tiltedCamera();
        camera.projection = mode;
        camera.pivot = camera.focus + camera.right() * 1.5f + camera.up() * 0.7f - camera.forward() * 2.0f;
        const Vec3 inView = cumadh::transformPoint(camera.viewMatrix(), camera.pivot);
        const Vec3 onScreen = cumadh::transformPoint(camera.viewProjection(1.5f), camera.pivot);
        const float focusDistance = camera.distance;

        camera.orbit(0.8f, -0.4f);
        checkVec(cumadh::transformPoint(camera.viewMatrix(), camera.pivot), inView, 1e-4);
        checkVec(cumadh::transformPoint(camera.viewProjection(1.5f), camera.pivot), onScreen, 1e-4);
        CHECK_THAT(camera.distance, WithinAbs(focusDistance, 1e-6));
        // The focus turned with the camera: it is no longer where it was.
        CHECK(cumadh::length(camera.focus - tiltedCamera().focus) > 0.1f);
    }
}

TEST_CASE("Camera: orbit tumbles about the focus point when the pivot is there", "[camera]") {
    Camera camera = tiltedCamera();
    const Vec3 focus = camera.focus;
    camera.orbit(1.0f, 0.5f);
    checkVec(camera.focus, focus);
    CHECK_THAT(cumadh::length(camera.eye() - focus), WithinAbs(7.0, 1e-4));

    // Tumbling over the top is allowed (no clamp) and the angles stay wrapped.
    for (int i = 0; i < 100; ++i) {
        camera.orbit(0.3f, 0.3f);
    }
    CHECK(std::abs(camera.yaw) <= 3.1416f);
    CHECK(std::abs(camera.pitch) <= 3.1416f);
    CHECK_THAT(cumadh::length(camera.eye() - focus), WithinAbs(7.0, 1e-3));
}

TEST_CASE("Camera: track moves focus and eye together in the view plane", "[camera]") {
    Camera camera = tiltedCamera();
    const Vec3 eyeBefore = camera.eye();
    const Vec3 forwardBefore = camera.forward();
    camera.track(2.0f, -1.0f);
    const Vec3 moved = camera.eye() - eyeBefore;
    checkVec(moved, camera.right() * 2.0f - camera.up());
    checkVec(camera.forward(), forwardBefore);

    // worldUnitsPerPixel: tracking by N pixels' worth moves a focus-plane point N pixels.
    const float heightPx = 800.0f;
    Camera still = tiltedCamera();
    const Vec3 point = still.focus;
    const float before = cumadh::transformPoint(still.viewProjection(1.0f), point).x;
    still.track(-100.0f * still.worldUnitsPerPixel(heightPx), 0.0f);
    const float after = cumadh::transformPoint(still.viewProjection(1.0f), point).x;
    // NDC spans 2 units over the viewport width (= height at aspect 1).
    CHECK_THAT((after - before) * heightPx / 2.0f, WithinAbs(100.0, 1e-2));
}

TEST_CASE("Camera: dolly scales the distance and stops before the focus", "[camera]") {
    Camera camera = tiltedCamera();
    camera.dolly(0.5f);
    CHECK_THAT(camera.distance, WithinAbs(3.5, 1e-6));
    camera.dolly(0.0f); // ignored
    camera.dolly(-2.0f);
    CHECK_THAT(camera.distance, WithinAbs(3.5, 1e-6));
    for (int i = 0; i < 200; ++i) {
        camera.dolly(0.5f);
    }
    CHECK(camera.distance > camera.nearClip);
}

TEST_CASE("Camera: axis views look along the named world axes", "[camera]") {
    Camera camera;
    camera.setViewAxis(ViewAxis::Front);
    checkVec(camera.forward(), {0, 0, -1});
    camera.setViewAxis(ViewAxis::Back);
    checkVec(camera.forward(), {0, 0, 1});
    camera.setViewAxis(ViewAxis::Right);
    checkVec(camera.forward(), {-1, 0, 0});
    camera.setViewAxis(ViewAxis::Left);
    checkVec(camera.forward(), {1, 0, 0});
    camera.setViewAxis(ViewAxis::Top);
    checkVec(camera.forward(), {0, -1, 0});
    checkVec(camera.up(), {0, 0, -1}); // model's back at the top of the screen
    camera.setViewAxis(ViewAxis::Bottom);
    checkVec(camera.forward(), {0, 1, 0});
}
