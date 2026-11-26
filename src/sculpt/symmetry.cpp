#include "sculpt/symmetry.h"

#include <array>

namespace cumadh::sculpt {
namespace {

constexpr std::array<std::string_view, 5> kModeIds = {"off", "world", "local", "tangent", "topological"};
constexpr std::array<std::string_view, 3> kAxisIds = {"x", "y", "z"};

float along(Vec3 v, SymmetryAxis axis) {
    switch (axis) {
    case SymmetryAxis::X: return v.x;
    case SymmetryAxis::Y: return v.y;
    case SymmetryAxis::Z: return v.z;
    }
    return v.x;
}

} // namespace

std::string_view symmetryModeId(SymmetryMode mode) { return kModeIds[static_cast<std::size_t>(mode)]; }

std::optional<SymmetryMode> symmetryModeFromId(std::string_view id) {
    for (std::size_t i = 0; i < kModeIds.size(); ++i) {
        if (kModeIds[i] == id) {
            return static_cast<SymmetryMode>(i);
        }
    }
    return std::nullopt;
}

std::string_view symmetryAxisId(SymmetryAxis axis) { return kAxisIds[static_cast<std::size_t>(axis)]; }

std::optional<SymmetryAxis> symmetryAxisFromId(std::string_view id) {
    for (std::size_t i = 0; i < kAxisIds.size(); ++i) {
        if (kAxisIds[i] == id) {
            return static_cast<SymmetryAxis>(i);
        }
    }
    return std::nullopt;
}

float MirrorPlane::signedDistance(Vec3 p) const { return along(p, axis) - along(point, axis); }

Vec3 MirrorPlane::reflect(Vec3 p) const {
    // 2c - x: with c = 0 that is 0 - x, exactly -x.
    const float c = along(point, axis);
    switch (axis) {
    case SymmetryAxis::X: return {2.0f * c - p.x, p.y, p.z};
    case SymmetryAxis::Y: return {p.x, 2.0f * c - p.y, p.z};
    case SymmetryAxis::Z: return {p.x, p.y, 2.0f * c - p.z};
    }
    return p;
}

Vec3 MirrorPlane::reflectVector(Vec3 v) const {
    switch (axis) {
    case SymmetryAxis::X: return {-v.x, v.y, v.z};
    case SymmetryAxis::Y: return {v.x, -v.y, v.z};
    case SymmetryAxis::Z: return {v.x, v.y, -v.z};
    }
    return v;
}

} // namespace cumadh::sculpt
