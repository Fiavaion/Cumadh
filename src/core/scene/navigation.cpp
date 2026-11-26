#include "core/scene/navigation.h"

#include <algorithm>
#include <cmath>

namespace cumadh {
namespace {

constexpr float kRadiansPerDegree = 3.14159265359f / 180.0f;

// Half the visible height at the focus distance; both projections show the same area
// there (core/scene/camera.h).
float halfHeightAtFocus(const Camera& camera) {
    return camera.distance * std::tan(camera.fieldOfViewY * 0.5f);
}

// Pixel -> normalised device coordinates in [-1, 1], +y up.
Vec2 toNdc(Vec2 pixel, Vec2 viewportPixels) {
    const float width = std::max(viewportPixels.x, 1.0f);
    const float height = std::max(viewportPixels.y, 1.0f);
    return {2.0f * pixel.x / width - 1.0f, 1.0f - 2.0f * pixel.y / height};
}

} // namespace

void tumble(Camera& camera, Vec2 dragPixels, const NavigationSettings& settings) {
    const float rate = settings.tumbleDegreesPerPixel * kRadiansPerDegree;
    // Upside down (tumbled over the top), the camera's right axis points the other way
    // across the screen relative to world yaw, so flip the horizontal sense.
    const float horizontalSign = camera.up().y < 0.0f ? -1.0f : 1.0f;
    camera.orbit(-dragPixels.x * rate * horizontalSign, -dragPixels.y * rate);
}

void track(Camera& camera, Vec2 dragPixels, float viewportHeightPixels) {
    // The model follows the cursor, so the camera moves the opposite way. Screen +y is
    // down, camera up() is up: a drag down moves the camera up.
    const float scale = camera.worldUnitsPerPixel(viewportHeightPixels);
    camera.track(-dragPixels.x * scale, dragPixels.y * scale);
}

void dollyDrag(Camera& camera, Vec2 dragPixels, const NavigationSettings& settings) {
    const float amount = dragPixels.x - dragPixels.y;
    camera.dolly(std::exp(-amount * settings.dollyRatePerPixel)); // Camera::dolly keeps the eye off the focus
}

void wheelZoom(Camera& camera, float notches, std::optional<Vec2> cursorPixel, Vec2 viewportPixels,
               const NavigationSettings& settings) {
    const float before = camera.distance;
    camera.dolly(std::pow(settings.wheelZoomPerNotch, notches));
    if (!settings.wheelTowardCursor || !cursorPixel || !(before > 0.0f)) {
        return;
    }
    // Keep the focus-plane point under the cursor fixed on screen. On the focus plane,
    // screen position is proportional to (point - focus) / distance, so after scaling
    // the distance by f the focus must move by (1 - f) of the offset to that point.
    const float factor = camera.distance / before;
    const Vec2 ndc = toNdc(*cursorPixel, viewportPixels);
    const float halfHeight = before * std::tan(camera.fieldOfViewY * 0.5f);
    const float aspect = std::max(viewportPixels.x, 1.0f) / std::max(viewportPixels.y, 1.0f);
    const Vec3 offset = camera.right() * (ndc.x * halfHeight * aspect) + camera.up() * (ndc.y * halfHeight);
    camera.focus += offset * (1.0f - factor);
}

void setOrthographicView(Camera& camera, ViewAxis axis) {
    camera.setViewAxis(axis);
    camera.projection = ProjectionMode::Orthographic;
}

void togglePerspective(Camera& camera) {
    camera.projection = camera.projection == ProjectionMode::Perspective ? ProjectionMode::Orthographic
                                                                         : ProjectionMode::Perspective;
}

Ray rayThroughPixel(const Camera& camera, Vec2 pixel, Vec2 viewportPixels) {
    const Vec2 ndc = toNdc(pixel, viewportPixels);
    const float aspect = std::max(viewportPixels.x, 1.0f) / std::max(viewportPixels.y, 1.0f);
    const Vec3 forward = camera.forward();
    if (camera.projection == ProjectionMode::Orthographic) {
        const float halfHeight = halfHeightAtFocus(camera);
        const Vec3 onEyePlane = camera.eye() + camera.right() * (ndc.x * halfHeight * aspect) +
                                camera.up() * (ndc.y * halfHeight);
        // The orthographic depth range starts farClip behind the eye (camera.h).
        return {onEyePlane - forward * camera.farClip, forward};
    }
    const float tanHalf = std::tan(camera.fieldOfViewY * 0.5f);
    const Vec3 direction =
        forward + camera.right() * (ndc.x * tanHalf * aspect) + camera.up() * (ndc.y * tanHalf);
    return {camera.eye(), normalize(direction)};
}

PixelProjection::PixelProjection(const Camera& camera, Vec2 viewportPixels)
    : m_eye(camera.eye()), m_right(camera.right()), m_up(camera.up()), m_forward(camera.forward()),
      m_orthographic(camera.projection == ProjectionMode::Orthographic),
      m_size{std::max(viewportPixels.x, 1.0f), std::max(viewportPixels.y, 1.0f)} {
    // As rayThroughPixel: the same half extents, so the two are each other's inverse.
    m_halfHeight = m_orthographic ? halfHeightAtFocus(camera) : std::tan(camera.fieldOfViewY * 0.5f);
    m_halfWidth = m_halfHeight * (m_size.x / m_size.y);
}

std::optional<Vec2> PixelProjection::operator()(Vec3 point) const {
    const Vec3 v = point - m_eye;
    float depth = 1.0f; // orthographic: the extents do not shrink with depth
    if (!m_orthographic) {
        depth = dot(v, m_forward);
        if (!(depth > 0.0f)) {
            return std::nullopt;
        }
    }
    const Vec2 ndc{dot(v, m_right) / (depth * m_halfWidth), dot(v, m_up) / (depth * m_halfHeight)};
    return Vec2{(ndc.x + 1.0f) * 0.5f * m_size.x, (1.0f - ndc.y) * 0.5f * m_size.y};
}

} // namespace cumadh
