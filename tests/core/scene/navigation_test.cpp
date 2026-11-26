// Navigation maths (MUDBOX_PARITY §2): tumble, track, dolly, wheel, ortho presets,
// pixel rays, focus on a picked point, and bookmarks.

#include "core/math/mat4.h"
#include "core/scene/camera.h"
#include "core/scene/camera_bookmarks.h"
#include "core/scene/navigation.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <optional>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using cumadh::Camera;
using cumadh::NavigationSettings;
using cumadh::ProjectionMode;
using cumadh::Vec2;
using cumadh::Vec3;
using cumadh::ViewAxis;

namespace {

constexpr float kDegrees = 3.14159265359f / 180.0f;
constexpr Vec2 kViewport{800.0f, 600.0f};

void checkVec(Vec3 actual, Vec3 expected, double tolerance = 1e-4) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, tolerance));
    CHECK_THAT(actual.y, WithinAbs(expected.y, tolerance));
    CHECK_THAT(actual.z, WithinAbs(expected.z, tolerance));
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

// Where a world point lands in the viewport, in pixels (top-left origin, +y down).
Vec2 toPixel(const Camera& camera, Vec3 point) {
    const Vec3 ndc = cumadh::transformPoint(camera.viewProjection(kViewport.x / kViewport.y), point);
    return {(ndc.x + 1.0f) * 0.5f * kViewport.x, (ndc.y + 1.0f) * 0.5f * kViewport.y};
}

void checkPixel(Vec2 actual, Vec2 expected, double tolerance = 0.05) {
    CHECK_THAT(actual.x, WithinAbs(expected.x, tolerance));
    CHECK_THAT(actual.y, WithinAbs(expected.y, tolerance));
}

} // namespace

TEST_CASE("Tumble with the pivot at the focus orbits about the focus and keeps the distance",
          "[navigation][tumble]") {
    Camera camera = tiltedCamera();
    const Vec3 focus = camera.focus;
    const NavigationSettings settings;
    const Vec2 drag = GENERATE(Vec2{120, 0}, Vec2{0, -80}, Vec2{35, 250}, Vec2{-400, 90});
    cumadh::tumble(camera, drag, settings);
    checkVec(camera.focus, focus);
    CHECK_THAT(camera.distance, WithinAbs(7.0, 1e-6));
    CHECK_THAT(cumadh::length(camera.eye() - camera.focus), WithinAbs(7.0, 1e-4));
}

TEST_CASE("Tumble rate and direction: pixels to degrees, the model follows the cursor",
          "[navigation][tumble]") {
    Camera camera; // front view
    NavigationSettings settings;
    settings.tumbleDegreesPerPixel = 0.5f;
    cumadh::tumble(camera, {90, 0}, settings); // 90 px right = 45 degrees
    CHECK_THAT(camera.yaw, WithinAbs(-45 * kDegrees, 1e-5));
    CHECK(camera.eye().x < 0.0f);              // the eye moved left, so the model turned right
    cumadh::tumble(camera, {0, 60}, settings); // 60 px down = 30 degrees, the eye rises
    CHECK_THAT(camera.pitch, WithinAbs(-30 * kDegrees, 1e-5));
    CHECK(camera.eye().y > 0.0f);
}

TEST_CASE("Tumble upside down keeps the horizontal sense on screen", "[navigation][tumble]") {
    Camera camera;
    camera.pitch = 150 * kDegrees; // tumbled over the top
    REQUIRE(camera.up().y < 0.0f);
    const float yaw = camera.yaw;
    cumadh::tumble(camera, {10, 0}, NavigationSettings{});
    CHECK(camera.yaw > yaw); // opposite to the upright case
}

TEST_CASE("Track moves focus and eye together and keeps the picked point under the cursor",
          "[navigation][track]") {
    Camera camera = tiltedCamera();
    const Vec3 offset = camera.eye() - camera.focus;
    const Vec3 onFocusPlane = camera.focus + camera.right() * 1.3f + camera.up() * -0.4f;
    const Vec2 before = toPixel(camera, onFocusPlane);

    cumadh::track(camera, {37, -21}, kViewport.y);
    checkVec(camera.eye() - camera.focus, offset); // same orientation and distance
    CHECK_THAT(camera.distance, WithinAbs(7.0, 1e-6));
    checkPixel(toPixel(camera, onFocusPlane), {before.x + 37, before.y - 21});
}

TEST_CASE("Track works the same in orthographic views", "[navigation][track]") {
    Camera camera = tiltedCamera();
    camera.projection = ProjectionMode::Orthographic;
    const Vec3 point = camera.focus + camera.right() * 0.5f;
    const Vec2 before = toPixel(camera, point);
    cumadh::track(camera, {-12, 30}, kViewport.y);
    checkPixel(toPixel(camera, point), {before.x - 12, before.y + 30});
}

TEST_CASE("Dolly is proportional to the distance and never crosses the focus", "[navigation][dolly]") {
    Camera camera = tiltedCamera();
    const Vec3 focus = camera.focus;
    const Vec3 forward = camera.forward();
    NavigationSettings settings;
    settings.dollyRatePerPixel = 0.005f;

    cumadh::dollyDrag(camera, {200, 0}, settings); // right: in, by a factor of e
    CHECK_THAT(camera.distance, WithinRel(7.0 / std::exp(1.0), 1e-5));
    checkVec(camera.focus, focus);
    checkVec(camera.forward(), forward);

    cumadh::dollyDrag(camera, {0, 200}, settings); // down: out again
    CHECK_THAT(camera.distance, WithinRel(7.0, 1e-5));
    cumadh::dollyDrag(camera, {0, -200}, settings); // up: in
    CHECK_THAT(camera.distance, WithinRel(7.0 / std::exp(1.0), 1e-5));

    // The same drag in pixels is the same fraction at any distance.
    Camera far = tiltedCamera();
    far.distance = 700;
    cumadh::dollyDrag(far, {50, 0}, settings);
    CHECK_THAT(far.distance / 700.0, WithinRel(std::exp(-0.25), 1e-5));

    // A huge drag stops short of the focus: the eye stays in front of it.
    cumadh::dollyDrag(camera, {1e6f, 0}, settings);
    CHECK(camera.distance > 0.0f);
    CHECK(cumadh::dot(camera.focus - camera.eye(), forward) > 0.0f);
    checkVec(camera.focus, focus);
}

TEST_CASE("Wheel zooms in on forward notches, toward the centre or the cursor", "[navigation][wheel]") {
    NavigationSettings settings;
    settings.wheelZoomPerNotch = 0.9f;

    SECTION("toward the centre") {
        settings.wheelTowardCursor = false;
        Camera camera = tiltedCamera();
        cumadh::wheelZoom(camera, 2.0f, Vec2{100, 100}, kViewport, settings);
        CHECK_THAT(camera.distance, WithinRel(7.0 * 0.81, 1e-5));
        checkVec(camera.focus, tiltedCamera().focus);
        cumadh::wheelZoom(camera, -2.0f, std::nullopt, kViewport, settings);
        CHECK_THAT(camera.distance, WithinRel(7.0, 1e-5));
    }
    SECTION("toward the cursor keeps the focus-plane point under it") {
        const ProjectionMode mode = GENERATE(ProjectionMode::Perspective, ProjectionMode::Orthographic);
        Camera camera = tiltedCamera();
        camera.projection = mode;
        const Vec2 cursor{620, 150};
        const cumadh::Ray ray = cumadh::rayThroughPixel(camera, cursor, kViewport);
        const float t = cumadh::dot(camera.focus - ray.origin, camera.forward()) /
                        cumadh::dot(ray.direction, camera.forward());
        const Vec3 underCursor = ray.origin + ray.direction * t;
        cumadh::wheelZoom(camera, 3.0f, cursor, kViewport, settings);
        CHECK(camera.distance < 7.0f);
        checkPixel(toPixel(camera, underCursor), {cursor.x, cursor.y}, 0.1);
    }
}

TEST_CASE("Orthographic presets look down the right axes", "[navigation][ortho]") {
    struct Case {
        ViewAxis axis;
        Vec3 forward;
    };
    const Case c = GENERATE(Case{ViewAxis::Front, {0, 0, -1}}, Case{ViewAxis::Back, {0, 0, 1}},
                            Case{ViewAxis::Right, {-1, 0, 0}}, Case{ViewAxis::Left, {1, 0, 0}},
                            Case{ViewAxis::Top, {0, -1, 0}}, Case{ViewAxis::Bottom, {0, 1, 0}});
    Camera camera = tiltedCamera();
    cumadh::setOrthographicView(camera, c.axis);
    CHECK(camera.projection == ProjectionMode::Orthographic);
    checkVec(camera.forward(), c.forward, 1e-6);
    checkVec(camera.focus, tiltedCamera().focus);
    CHECK_THAT(camera.distance, WithinAbs(7.0, 1e-6));
    // Screen up stays world up for the side views; Top has -Z (the back) up, as in Maya.
    if (c.axis == ViewAxis::Top) {
        checkVec(camera.up(), {0, 0, -1}, 1e-6);
    } else if (c.axis != ViewAxis::Bottom) {
        checkVec(camera.up(), {0, 1, 0}, 1e-6);
    }
}

TEST_CASE("Space toggles perspective and orthographic and keeps the view", "[navigation][ortho]") {
    Camera camera = tiltedCamera();
    cumadh::togglePerspective(camera);
    CHECK(camera.projection == ProjectionMode::Orthographic);
    cumadh::togglePerspective(camera);
    CHECK(camera.projection == ProjectionMode::Perspective);
    checkVec(camera.eye(), tiltedCamera().eye());
}

TEST_CASE("Pixel rays go through the pixel they were made for", "[navigation][pick]") {
    const ProjectionMode mode = GENERATE(ProjectionMode::Perspective, ProjectionMode::Orthographic);
    Camera camera = tiltedCamera();
    camera.projection = mode;
    const Vec2 pixel = GENERATE(Vec2{400, 300}, Vec2{10, 590}, Vec2{777, 42});
    const cumadh::Ray ray = cumadh::rayThroughPixel(camera, pixel, kViewport);
    CHECK_THAT(cumadh::length(ray.direction), WithinAbs(1.0, 1e-5));
    const Vec3 somewhereAhead = ray.origin + ray.direction * (camera.farClip + 5.0f);
    checkPixel(toPixel(camera, somewhereAhead), pixel, 0.05);
    if (mode == ProjectionMode::Perspective && pixel == Vec2{400, 300}) {
        checkVec(ray.direction, camera.forward(), 1e-5); // the centre ray is the view axis
    }
}

TEST_CASE("Orthographic pixel rays start on the view plane, offset by the pixel, behind the eye",
          "[navigation][pick]") {
    Camera camera = tiltedCamera();
    camera.projection = ProjectionMode::Orthographic;
    const float halfHeight = camera.distance * std::tan(camera.fieldOfViewY * 0.5f);
    const float aspect = kViewport.x / kViewport.y;
    for (const Vec2 pixel : {Vec2{400, 300}, Vec2{10, 590}, Vec2{777, 42}}) {
        const cumadh::Ray ray = cumadh::rayThroughPixel(camera, pixel, kViewport);
        checkVec(ray.direction, camera.forward(), 1e-5); // parallel rays
        // Sideways, the origin is where the pixel is on the view plane, not at the eye.
        const Vec3 fromEye = ray.origin - camera.eye();
        const float ndcX = 2.0f * pixel.x / kViewport.x - 1.0f;
        const float ndcY = 1.0f - 2.0f * pixel.y / kViewport.y;
        CHECK_THAT(cumadh::dot(fromEye, camera.right()), WithinAbs(ndcX * halfHeight * aspect, 1e-3));
        CHECK_THAT(cumadh::dot(fromEye, camera.up()), WithinAbs(ndcY * halfHeight, 1e-3));
        // Along the view axis it starts where the orthographic depth range starts,
        // farClip behind the eye, so a visible point behind the eye can still be picked.
        CHECK_THAT(cumadh::dot(fromEye, camera.forward()), WithinRel(-camera.farClip, 1e-5f));
    }
}

namespace {

// A surface point off the view centre and nearer than the focus, as a pick returns.
Vec3 offCentrePoint(const Camera& camera) {
    return camera.focus + camera.right() * 1.2f + camera.up() * -0.5f + camera.forward() * -1.5f;
}

} // namespace

TEST_CASE("Setting the tumble pivot leaves the view and projection bit-identical", "[navigation][pivot]") {
    // §2 tumble on object, as in Mudbox: the click does not move the view.
    const ProjectionMode mode = GENERATE(ProjectionMode::Perspective, ProjectionMode::Orthographic);
    Camera camera = tiltedCamera();
    camera.projection = mode;
    const float aspect = kViewport.x / kViewport.y;
    const cumadh::Mat4 view = camera.viewMatrix();
    const cumadh::Mat4 projection = camera.projectionMatrix(aspect);
    const Vec3 point = offCentrePoint(camera);

    cumadh::setTumblePivot(camera, point);
    CHECK(camera.pivot == point);
    const cumadh::Mat4 viewAfter = camera.viewMatrix();
    const cumadh::Mat4 projectionAfter = camera.projectionMatrix(aspect);
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            CHECK(viewAfter.at(row, column) == view.at(row, column));
            CHECK(projectionAfter.at(row, column) == projection.at(row, column));
        }
    }
}

TEST_CASE("A tumble after a pivot pick keeps the picked point on its pixel and at its distance",
          "[navigation][pivot]") {
    const ProjectionMode mode = GENERATE(ProjectionMode::Perspective, ProjectionMode::Orthographic);
    const Vec2 drag = GENERATE(Vec2{120, 0}, Vec2{0, -80}, Vec2{35, 250}, Vec2{-400, 90});
    Camera camera = tiltedCamera();
    camera.projection = mode;
    const Vec3 point = offCentrePoint(camera);
    const Vec2 pixelAtClick = toPixel(camera, point);
    const float distanceAtClick = cumadh::length(point - camera.eye());

    cumadh::setTumblePivot(camera, point);
    cumadh::tumble(camera, drag, NavigationSettings{});

    // The point never moved on screen: not on the click, not during the tumble.
    checkPixel(toPixel(camera, point), pixelAtClick, 0.05);
    CHECK_THAT(cumadh::length(point - camera.eye()), WithinRel(distanceAtClick, 1e-5f));
    CHECK_THAT(camera.distance, WithinAbs(7.0, 1e-6)); // focus distance (ortho zoom) kept
    CHECK(camera.pivot == point);
    const bool turned = camera.yaw != tiltedCamera().yaw || camera.pitch != tiltedCamera().pitch;
    CHECK(turned);
}

TEST_CASE("Track, dolly and wheel leave the pivot where it is in the world", "[navigation][pivot]") {
    Camera camera = tiltedCamera();
    const Vec3 point = offCentrePoint(camera);
    cumadh::setTumblePivot(camera, point);
    cumadh::track(camera, {37, -21}, kViewport.y);
    cumadh::dollyDrag(camera, {60, 0}, NavigationSettings{});
    cumadh::wheelZoom(camera, 2.0f, Vec2{620, 150}, kViewport, NavigationSettings{});
    CHECK(camera.pivot == point);
}

TEST_CASE("Camera bookmarks round-trip the whole camera", "[navigation][bookmarks]") {
    cumadh::CameraBookmarks bookmarks;
    Camera camera = tiltedCamera();
    camera.projection = ProjectionMode::Orthographic;
    camera.fieldOfViewY = 0.5f;
    cumadh::setTumblePivot(camera, offCentrePoint(camera));
    bookmarks.store(3, camera);
    CHECK(bookmarks.isStored(3));
    CHECK_FALSE(bookmarks.isStored(1));

    Camera moved = camera;
    cumadh::tumble(moved, {100, 50}, NavigationSettings{});
    bookmarks.store(9, moved);
    const std::optional<Camera> recalled = bookmarks.recall(3);
    REQUIRE(recalled);
    CHECK(recalled->focus == camera.focus);
    CHECK(recalled->pivot == camera.pivot);
    CHECK(recalled->distance == camera.distance);
    CHECK(recalled->yaw == camera.yaw);
    CHECK(recalled->pitch == camera.pitch);
    CHECK(recalled->projection == ProjectionMode::Orthographic);
    CHECK(recalled->fieldOfViewY == 0.5f);
    CHECK(bookmarks.recall(9)->yaw == moved.yaw);

    CHECK_FALSE(bookmarks.recall(0));
    CHECK_FALSE(bookmarks.recall(10));
    bookmarks.store(10, camera); // ignored
    bookmarks.clear(3);
    CHECK_FALSE(bookmarks.isStored(3));
}

TEST_CASE("Pixel projection is the inverse of the pixel ray and agrees with the view projection",
          "[navigation][pick]") {
    const ProjectionMode mode = GENERATE(ProjectionMode::Perspective, ProjectionMode::Orthographic);
    Camera camera = tiltedCamera();
    camera.projection = mode;
    const cumadh::PixelProjection project(camera, kViewport);
    for (const Vec2 pixel : {Vec2{400, 300}, Vec2{10, 590}, Vec2{777, 42}}) {
        const cumadh::Ray ray = cumadh::rayThroughPixel(camera, pixel, kViewport);
        const Vec3 point = ray.origin + ray.direction * (camera.farClip * 0.5f + 3.0f);
        const std::optional<Vec2> projected = project(point);
        REQUIRE(projected.has_value());
        checkPixel(*projected, pixel, 0.05);
        checkPixel(*projected, toPixel(camera, point), 0.05); // the renderer's matrices
    }
    if (mode == ProjectionMode::Perspective) { // the eye plane and behind it: no pixel
        CHECK_FALSE(project(camera.eye()).has_value());
        CHECK_FALSE(project(camera.eye() - camera.forward()).has_value());
    } else { // orthographic views show what lies behind the eye too
        CHECK(project(camera.eye() - camera.forward()).has_value());
    }
}
