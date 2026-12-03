#pragma once

// A small CPU rasteriser for looking at a remesh (docs/design/remesh-rework.md R1): an
// orthographic camera, two-sided Lambert shading, a z-buffer, faces turned away from the
// viewer tinted red (a shard turned inside out shows red), and an optional wire overlay.
// It is for the remesh quality tool and the remesher's diagnostics only, not the viewport.

#include "core/math/vec.h"
#include "core/mesh/mesh.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace cumadh::remesh_test {

// An orthographic view. The viewer looks along -direction, where direction is
// (sin yaw, 0, cos yaw): yaw 0 looks from +Z (the starters' front), 90 from +X. The picture
// shows the window [x0, x1] x [y0, y1] of the screen plane, whose x axis is
// (cos yaw, 0, -sin yaw) and y axis world +Y.
struct View {
    float yawDegrees = 0.0f;
    float x0 = -1.0f;
    float x1 = 1.0f;
    float y0 = -1.0f;
    float y1 = 1.0f;
    int width = 800; // the height follows from the window's aspect
};

// The whole of `mesh` seen from `yawDegrees`, with a 4 % margin.
View fitView(const Mesh& mesh, float yawDegrees, int width);
// A square window `halfWidth` either side of `centre`, seen from `yawDegrees`.
View closeUpView(Vec3 centre, float halfWidth, float yawDegrees, int width);

struct Picture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgb; // row-major, top row first
};

// `mesh` drawn through `view`; with `wire`, its edges drawn over the shading.
Picture renderMesh(const Mesh& mesh, const View& view, bool wire = false);

// Writes `picture` as a PNG (or any format io::writeImage knows by `path`'s extension).
// Returns an empty string on success, otherwise the error.
std::string savePicture(const std::filesystem::path& path, const Picture& picture);

} // namespace cumadh::remesh_test
