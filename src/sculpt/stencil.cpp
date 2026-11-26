#include "sculpt/stencil.h"

#include "sculpt/json_fields.h"
#include "sculpt/json_number.h"

#include <algorithm>
#include <cmath>

namespace cumadh::sculpt {
namespace {

constexpr float kDegreesToRadians = 3.14159265358979323846f / 180.0f;

// The image's x and y axes on screen (stencil.h).
struct Axes {
    Vec2 x;
    Vec2 y;
};

Axes axesOf(float angleDegrees) {
    const float radians = angleDegrees * kDegreesToRadians;
    const float c = std::cos(radians);
    const float s = std::sin(radians);
    return {Vec2{c, s}, Vec2{-s, c}};
}

// `degrees` wrapped into (-180, 180].
float wrapAngle(float degrees) {
    float wrapped = std::fmod(degrees, 360.0f); // (-360, 360)
    if (wrapped > 180.0f) {
        wrapped -= 360.0f;
    } else if (wrapped <= -180.0f) {
        wrapped += 360.0f;
    }
    return wrapped;
}

} // namespace

json::Value toJson(const StencilOptions& options) {
    return json::Object{
        {"enabled", options.enabled}, {"image", options.image}, {"opacity", shortestDecimal(options.opacity)},
        {"invert", options.invert},   {"tile", options.tile},
    };
}

bool readStencilOptions(const json::Value& object, StencilOptions& options, std::string& error) {
    if (!object.isObject()) {
        error = "must be an object";
        return false;
    }
    return readBool(object, "enabled", options.enabled, error) &&
           readString(object, "image", options.image, error) &&
           readNumber(object, "opacity", 0.0f, 1.0f, false, options.opacity, error) &&
           readBool(object, "invert", options.invert, error) && readBool(object, "tile", options.tile, error);
}

StencilPlacement dragStencil(const StencilPlacement& placement, StencilDrag mode, Vec2 delta) {
    StencilPlacement result = placement;
    switch (mode) {
    case StencilDrag::Move: result.centre = placement.centre + delta; break;
    case StencilDrag::Rotate:
        result.angle = wrapAngle(placement.angle + delta.x * kStencilDegreesPerPixel);
        break;
    case StencilDrag::Scale:
        result.scale = std::clamp(placement.scale * std::exp2(delta.x / kStencilPixelsPerDoubling),
                                  StencilPlacement::kMinScale, StencilPlacement::kMaxScale);
        break;
    }
    return result;
}

StencilPlacement fitStencil(int width, int height, Vec2 viewport) {
    StencilPlacement placement;
    placement.centre = viewport * 0.5f;
    const float fit = std::min(viewport.x / static_cast<float>(std::max(width, 1)),
                               viewport.y / static_cast<float>(std::max(height, 1)));
    placement.scale = std::clamp(fit, StencilPlacement::kMinScale, StencilPlacement::kMaxScale);
    return placement;
}

Vec2 stencilImageToScreen(const StencilPlacement& placement, int width, int height, Vec2 imagePoint) {
    const Axes axes = axesOf(placement.angle);
    const Vec2 fromCentre =
        imagePoint - Vec2{static_cast<float>(width) * 0.5f, static_cast<float>(height) * 0.5f};
    return placement.centre + (axes.x * fromCentre.x + axes.y * fromCentre.y) * placement.scale;
}

StencilFrame makeStencilFrame(const StencilOptions& options, const StencilPlacement& placement,
                              const AlphaImage& image) {
    StencilFrame frame = makeStencilFrame(options, placement, image.width(), image.height());
    frame.image = &image;
    return frame;
}

StencilFrame makeStencilFrame(const StencilOptions& options, const StencilPlacement& placement, int width,
                              int height) {
    const Axes axes = axesOf(placement.angle);
    StencilFrame frame;
    frame.centre = placement.centre;
    frame.axisU = axes.x / (placement.scale * static_cast<float>(width));
    frame.axisV = axes.y / (placement.scale * static_cast<float>(height));
    frame.opacity = options.opacity;
    frame.invert = options.invert;
    frame.tile = options.tile;
    return frame;
}

Vec2 stencilUv(const StencilFrame& frame, Vec2 screen) {
    const Vec2 d = screen - frame.centre;
    return {0.5f + dot(d, frame.axisU), 0.5f + dot(d, frame.axisV)};
}

float stencilWeight(const StencilFrame& frame, Vec2 screen) {
    const Vec2 uv = stencilUv(frame, screen);
    float value = frame.tile ? frame.image->sampleTiled(uv) : frame.image->sampleClamped(uv);
    if (frame.invert) {
        value = 1.0f - value;
    }
    return 1.0f - frame.opacity * (1.0f - value);
}

} // namespace cumadh::sculpt
