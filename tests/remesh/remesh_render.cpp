#include "remesh_render.h"

#include "core/image/image.h"
#include "core/mesh/normals.h"
#include "io/image/image_io.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>

namespace cumadh::remesh_test {

namespace {

constexpr float kPi = 3.14159265358979f;

struct Axes {
    Vec3 right;
    Vec3 depth; // towards the viewer
};

Axes axesOf(float yawDegrees) {
    const float a = yawDegrees * kPi / 180.0f;
    return {{std::cos(a), 0.0f, -std::sin(a)}, {std::sin(a), 0.0f, std::cos(a)}};
}

int heightOf(const View& view) {
    return std::max(1, static_cast<int>(std::lround(view.width * (view.y1 - view.y0) / (view.x1 - view.x0))));
}

} // namespace

View fitView(const Mesh& mesh, float yawDegrees, int width) {
    const Axes axes = axesOf(yawDegrees);
    View view;
    view.yawDegrees = yawDegrees;
    view.width = width;
    float x0 = std::numeric_limits<float>::max();
    float x1 = std::numeric_limits<float>::lowest();
    float y0 = x0;
    float y1 = x1;
    for (const Vec3 p : mesh.positions) {
        const float x = dot(p, axes.right);
        x0 = std::min(x0, x);
        x1 = std::max(x1, x);
        y0 = std::min(y0, p.y);
        y1 = std::max(y1, p.y);
    }
    if (!(x1 > x0) || !(y1 > y0)) {
        return view;
    }
    const float margin = 0.04f * std::max(x1 - x0, y1 - y0);
    view.x0 = x0 - margin;
    view.x1 = x1 + margin;
    view.y0 = y0 - margin;
    view.y1 = y1 + margin;
    return view;
}

View closeUpView(Vec3 centre, float halfWidth, float yawDegrees, int width) {
    const Axes axes = axesOf(yawDegrees);
    const float cx = dot(centre, axes.right);
    View view;
    view.yawDegrees = yawDegrees;
    view.width = width;
    view.x0 = cx - halfWidth;
    view.x1 = cx + halfWidth;
    view.y0 = centre.y - halfWidth;
    view.y1 = centre.y + halfWidth;
    return view;
}

Picture renderMesh(const Mesh& mesh, const View& view, bool wire) {
    const Axes axes = axesOf(view.yawDegrees);
    const int width = view.width;
    const int height = heightOf(view);
    Picture picture;
    picture.width = width;
    picture.height = height;
    picture.rgb.assign(static_cast<std::size_t>(width) * height * 3, 40);
    std::vector<float> depth(static_cast<std::size_t>(width) * height, std::numeric_limits<float>::lowest());
    // Screen positions: x and y in pixels, z the depth towards the viewer.
    std::vector<Vec3> q(mesh.vertexCount());
    const float sx = width / (view.x1 - view.x0);
    const float sy = height / (view.y1 - view.y0);
    for (uint32_t v = 0; v < mesh.vertexCount(); ++v) {
        const Vec3 p = mesh.positions[v];
        q[v] = {(dot(p, axes.right) - view.x0) * sx, (view.y1 - p.y) * sy, dot(p, axes.depth)};
    }
    const auto put = [&](int x, int y, float z, uint8_t r, uint8_t g, uint8_t b) {
        const std::size_t i = static_cast<std::size_t>(y) * width + x;
        if (z > depth[i]) {
            depth[i] = z;
            picture.rgb[3 * i] = r;
            picture.rgb[3 * i + 1] = g;
            picture.rgb[3 * i + 2] = b;
        }
    };
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const auto v = mesh.faceVertices(f);
        const Vec3 n = polygonNormalTimesTwoArea(mesh, f);
        const float l = length(n);
        if (!(l > 0.0f)) {
            continue;
        }
        const Vec3 u = n / l;
        const float nz = dot(u, axes.depth);
        const float nx = dot(u, axes.right);
        const float shade = 0.12f + 0.88f * std::fabs(nz * 0.8f + u.y * 0.35f + nx * 0.2f);
        const auto g = static_cast<uint8_t>(std::clamp(shade, 0.0f, 1.0f) * 235.0f);
        const bool back = nz < 0.0f;
        const uint8_t r = back ? static_cast<uint8_t>(std::min(255, g + 60)) : g;
        const uint8_t gb = back ? static_cast<uint8_t>(g / 3) : g;
        for (std::size_t k = 1; k + 1 < v.size(); ++k) {
            const Vec3 A = q[v[0]];
            const Vec3 B = q[v[k]];
            const Vec3 C = q[v[k + 1]];
            const float area = (B.x - A.x) * (C.y - A.y) - (B.y - A.y) * (C.x - A.x);
            if (std::fabs(area) < 1e-12f) {
                continue;
            }
            const int minX = std::max(0, static_cast<int>(std::floor(std::min({A.x, B.x, C.x}))));
            const int maxX = std::min(width - 1, static_cast<int>(std::ceil(std::max({A.x, B.x, C.x}))));
            const int minY = std::max(0, static_cast<int>(std::floor(std::min({A.y, B.y, C.y}))));
            const int maxY = std::min(height - 1, static_cast<int>(std::ceil(std::max({A.y, B.y, C.y}))));
            for (int y = minY; y <= maxY; ++y) {
                for (int x = minX; x <= maxX; ++x) {
                    const float px = x + 0.5f;
                    const float py = y + 0.5f;
                    const float w0 = ((B.x - px) * (C.y - py) - (B.y - py) * (C.x - px)) / area;
                    const float w1 = ((C.x - px) * (A.y - py) - (C.y - py) * (A.x - px)) / area;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) {
                        continue;
                    }
                    put(x, y, w0 * A.z + w1 * B.z + w2 * C.z, r, gb, gb);
                }
            }
        }
    }
    if (wire) {
        // Each edge stepped one pixel at a time, drawn where it is not behind the surface
        // (a depth tolerance of a pixel's worth of the window, so edges on the surface show).
        const float tolerance = 1.5f * (view.x1 - view.x0) / width;
        for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
            const auto v = mesh.faceVertices(f);
            for (std::size_t k = 0; k < v.size(); ++k) {
                const Vec3 A = q[v[k]];
                const Vec3 B = q[v[(k + 1) % v.size()]];
                const int steps = std::max(
                    1, static_cast<int>(std::ceil(std::max(std::fabs(B.x - A.x), std::fabs(B.y - A.y)))));
                if (steps > 4 * std::max(width, height)) {
                    continue;
                }
                for (int s = 0; s <= steps; ++s) {
                    const float t = static_cast<float>(s) / steps;
                    const int x = static_cast<int>(A.x + (B.x - A.x) * t);
                    const int y = static_cast<int>(A.y + (B.y - A.y) * t);
                    if (x < 0 || y < 0 || x >= width || y >= height) {
                        continue;
                    }
                    const std::size_t i = static_cast<std::size_t>(y) * width + x;
                    const float z = A.z + (B.z - A.z) * t;
                    if (z + tolerance >= depth[i]) {
                        picture.rgb[3 * i] = 20;
                        picture.rgb[3 * i + 1] = 60;
                        picture.rgb[3 * i + 2] = 150;
                    }
                }
            }
        }
    }
    return picture;
}

std::string savePicture(const std::filesystem::path& path, const Picture& picture) {
    std::string error;
    std::optional<Image> image =
        Image::create(picture.width, picture.height, 3, PixelType::UInt8, error, ColorSpace::Srgb);
    if (!image) {
        return error;
    }
    std::vector<uint8_t>& samples = *image->uint8Samples();
    std::copy(picture.rgb.begin(), picture.rgb.end(), samples.begin());
    return io::writeImage(path, *image);
}

} // namespace cumadh::remesh_test
