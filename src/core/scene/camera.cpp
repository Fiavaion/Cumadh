#include "core/scene/camera.h"

#include <algorithm>
#include <cmath>

namespace cumadh {
namespace {

constexpr float kHalfPi = 1.57079632679f;
constexpr float kPi = 3.14159265359f;

// The smallest distance dolly() allows, relative to the near plane, so the eye never
// reaches the focus point (the orbit would then degenerate).
constexpr float kMinDistanceInNearPlanes = 2.0f;
// After a dolly the far plane is at least this many focus distances away (TD-005): the
// framed model, within about a third of the framing distance of the focus, stays in front
// of it however far out the view goes. Framing sets far to 1000 radii (about 340 framing
// distances), so this only acts once the view is far out.
constexpr float kMinFarInDistances = 4.0f;

} // namespace

// The camera's orientation is R = Ry(yaw) * Rx(pitch). Its columns, R * (1,0,0),
// R * (0,1,0) and R * (0,0,-1), are the right, up and forward axes below. Pitch is not
// clamped: tumbling over the top turns the view upside down, as in Maya and Mudbox.
Vec3 Camera::forward() const {
    return {-std::cos(pitch) * std::sin(yaw), std::sin(pitch), -std::cos(pitch) * std::cos(yaw)};
}

Vec3 Camera::right() const { return {std::cos(yaw), 0.0f, -std::sin(yaw)}; }

Vec3 Camera::up() const {
    return {std::sin(pitch) * std::sin(yaw), std::cos(pitch), std::sin(pitch) * std::cos(yaw)};
}

Mat4 Camera::viewMatrix() const {
    // Rows are the camera axes (right, up, back = -forward); the translation moves the
    // eye to the origin.
    const Vec3 r = right();
    const Vec3 u = up();
    const Vec3 b = -forward();
    const Vec3 e = eye();
    Mat4 v = Mat4::identity();
    v.at(0, 0) = r.x;
    v.at(0, 1) = r.y;
    v.at(0, 2) = r.z;
    v.at(0, 3) = -dot(r, e);
    v.at(1, 0) = u.x;
    v.at(1, 1) = u.y;
    v.at(1, 2) = u.z;
    v.at(1, 3) = -dot(u, e);
    v.at(2, 0) = b.x;
    v.at(2, 1) = b.y;
    v.at(2, 2) = b.z;
    v.at(2, 3) = -dot(b, e);
    return v;
}

Mat4 Camera::projectionMatrix(float aspect) const {
    const float halfHeightAtFocus = distance * std::tan(fieldOfViewY * 0.5f);
    Mat4 p;
    if (projection == ProjectionMode::Perspective) {
        // x and y scale by the cotangent of the half angle; y is negated for Vulkan.
        // Depth: view z = -near -> 1, z = -far -> 0, via z_clip = a * z + b, w = -z.
        const float f = 1.0f / std::tan(fieldOfViewY * 0.5f);
        const float n = nearClip;
        const float fa = farClip;
        p.at(0, 0) = f / aspect;
        p.at(1, 1) = -f;
        p.at(2, 2) = n / (fa - n);
        p.at(2, 3) = n * fa / (fa - n);
        p.at(3, 2) = -1.0f;
    } else {
        // The visible half-height is what the perspective view shows at the focus.
        // Depth: view z = +farClip (behind the eye) -> 1, z = -farClip -> 0.
        const float n = -farClip;
        const float fa = farClip;
        p.at(0, 0) = 1.0f / (halfHeightAtFocus * aspect);
        p.at(1, 1) = -1.0f / halfHeightAtFocus;
        p.at(2, 2) = 1.0f / (fa - n);
        p.at(2, 3) = fa / (fa - n);
        p.at(3, 3) = 1.0f;
    }
    return p;
}

float Camera::worldUnitsPerPixel(float viewportHeightPixels) const {
    const float heightAtFocus = 2.0f * distance * std::tan(fieldOfViewY * 0.5f);
    return heightAtFocus / std::max(viewportHeightPixels, 1.0f);
}

void Camera::orbit(float yawDelta, float pitchDelta) {
    // §2 tumble about the pivot. Write the focus's offset from the pivot in the camera's
    // axes, turn the camera, and rebuild the offset from the same coordinates in the new
    // axes. Eye and focus then turn rigidly about the pivot with the camera, so the
    // pivot's view-space coordinates, R^T (pivot - eye), do not change.
    const Vec3 offset = focus - pivot;
    const float alongRight = dot(offset, right());
    const float alongUp = dot(offset, up());
    const float alongForward = dot(offset, forward());

    // Keep the angles in [-pi, pi) so they never grow without bound (float precision).
    const auto wrap = [](float angle) {
        return angle - 2.0f * kPi * std::floor((angle + kPi) / (2.0f * kPi));
    };
    yaw = wrap(yaw + yawDelta);
    pitch = wrap(pitch + pitchDelta);

    focus = pivot + right() * alongRight + up() * alongUp + forward() * alongForward;
}

void Camera::track(float rightDelta, float upDelta) { focus += right() * rightDelta + up() * upDelta; }

void Camera::dolly(float factor) {
    if (!(factor > 0.0f)) {
        return;
    }
    distance = std::max(distance * factor, nearClip * kMinDistanceInNearPlanes);
    // The far plane follows a view that zooms out (never back in: zooming in again keeps the
    // model in front of it). Reversed float depth keeps its precision at any far/near ratio.
    const float far = distance * kMinFarInDistances;
    if (far > farClip && std::isfinite(far)) {
        farClip = far;
    }
}

void Camera::frame(const Aabb& box, float aspect) {
    // The bounding sphere fits when its radius subtends the smaller half angle.
    const float halfY = fieldOfViewY * 0.5f;
    const float halfX = std::atan(std::tan(halfY) * std::max(aspect, 1e-3f));
    const float halfAngle = std::min(halfX, halfY);

    // An empty box, or one whose centre, size or framing distance is not a finite
    // float (a NaN or infinite vertex, or coordinates near the float limit), frames a
    // unit box at the origin instead: a non-finite camera could never be recovered.
    const auto finite = [](Vec3 v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); };
    Aabb framed = box;
    const float boxRadius = framed.radius();
    const bool usable = !framed.empty() && finite(framed.min) && finite(framed.max) &&
                        finite(framed.center()) && std::isfinite(boxRadius) &&
                        std::isfinite(boxRadius / std::sin(halfAngle)) && std::isfinite(boxRadius * 1000.0f);
    if (!usable) {
        framed = Aabb{};
        framed.extend({-1.0f, -1.0f, -1.0f});
        framed.extend({1.0f, 1.0f, 1.0f});
    }
    float radius = framed.radius();
    if (!(radius > 0.0f)) {
        radius = 1.0f; // a single point: frame a unit sphere around it
    }

    focus = framed.center();
    pivot = focus; // §2: the tumble pivot is the last framed (or clicked) point
    distance = radius / std::sin(halfAngle);
    nearClip = radius * 0.001f;
    farClip = radius * 1000.0f;
}

void Camera::setViewAxis(ViewAxis axis) {
    // Top and Bottom keep yaw 0, so -Z (the model's back) is up on screen in Top, as in Maya.
    struct Angles {
        float yaw;
        float pitch;
    };
    Angles angles{0.0f, 0.0f};
    switch (axis) {
    case ViewAxis::Front: angles = {0.0f, 0.0f}; break;
    case ViewAxis::Back: angles = {kPi, 0.0f}; break;
    case ViewAxis::Right: angles = {kHalfPi, 0.0f}; break;
    case ViewAxis::Left: angles = {-kHalfPi, 0.0f}; break;
    case ViewAxis::Top: angles = {0.0f, -kHalfPi}; break;
    case ViewAxis::Bottom: angles = {0.0f, kHalfPi}; break;
    }
    yaw = angles.yaw;
    pitch = angles.pitch;
}

} // namespace cumadh
