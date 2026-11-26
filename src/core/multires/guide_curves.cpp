#include "core/multires/guide_curves.h"

#include "core/multires/multires_mesh.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace cumadh {
namespace {

// A quad's own frame: corner r of its face sits at kCorner[r].
constexpr Vec2 kCorner[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.0f, 1.0f}};

Vec2 bilinear(const std::array<Vec2, 4>& c, Vec2 st) {
    const float s = st.x;
    const float t = st.y;
    return c[0] * ((1 - s) * (1 - t)) + c[1] * (s * (1 - t)) + c[2] * (s * t) + c[3] * ((1 - s) * t);
}

Vec3 bilinear(const std::array<Vec3, 4>& c, Vec2 st) {
    const float s = st.x;
    const float t = st.y;
    return c[0] * ((1 - s) * (1 - t)) + c[1] * (s * (1 - t)) + c[2] * (s * t) + c[3] * ((1 - s) * t);
}

Vec2 clampUnit(Vec2 st) { return {std::clamp(st.x, 0.0f, 1.0f), std::clamp(st.y, 0.0f, 1.0f)}; }

// Where corner r of child quad j of a quad sits in the parent's own frame. The child of
// corner j holds the parent's corner j at its own corner j (LESSON-API-004), so its corner r
// has the role (r - j) mod 4: 0 the parent's corner j, 1 the midpoint of edge j (corners j
// and j + 1), 2 the centre, 3 the midpoint of edge j - 1 (corners j - 1 and j).
std::array<Vec2, 4> childCornersInParent(uint32_t j) {
    const Vec2 corner = kCorner[j];
    const Vec2 next = kCorner[(j + 1) % 4];
    const Vec2 previous = kCorner[(j + 3) % 4];
    const Vec2 roles[4] = {corner, (corner + next) * 0.5f, {0.5f, 0.5f}, (previous + corner) * 0.5f};
    std::array<Vec2, 4> corners{};
    for (uint32_t r = 0; r < 4; ++r) {
        corners[r] = roles[(r + 4 - j) % 4];
    }
    return corners;
}

// The child quad of a parent quad that holds `uv` (the parent's own frame): the one at the
// nearest corner.
uint32_t childHolding(Vec2 uv) {
    if (uv.x < 0.5f) {
        return uv.y < 0.5f ? 0u : 3u;
    }
    return uv.y < 0.5f ? 1u : 2u;
}

// `uv` (the parent's frame) in child j's own frame. The child's corners form a half-size
// square, so the map is affine and its axes are perpendicular.
Vec2 toChild(Vec2 uv, uint32_t j) {
    const std::array<Vec2, 4> c = childCornersInParent(j);
    const Vec2 e1 = c[1] - c[0];
    const Vec2 e3 = c[3] - c[0];
    const Vec2 d = uv - c[0];
    return {dot(d, e1) / dot(e1, e1), dot(d, e3) / dot(e3, e3)};
}

// Which of a base face's level-1 children's corners holds the base corner: for a quad, the
// child's own corner j; for any other polygon, corner 0 (LESSON-API-004).
uint32_t vertexCorner(uint32_t cornerCount, uint32_t j) { return cornerCount == 4 ? j : 0u; }

// A level-1 child's own frame to the role frame of SurfaceAnchor, and back.
Vec2 ownToRoles(Vec2 uv, uint32_t p) {
    std::array<Vec2, 4> roles{};
    for (uint32_t r = 0; r < 4; ++r) {
        roles[r] = kCorner[(r + 4 - p) % 4];
    }
    return bilinear(roles, uv);
}
Vec2 rolesToOwn(Vec2 st, uint32_t p) {
    std::array<Vec2, 4> own{};
    for (uint32_t role = 0; role < 4; ++role) {
        own[role] = kCorner[(role + p) % 4];
    }
    return bilinear(own, st);
}

// The four role points of base face f's child quad j, on the base polygon itself: its corner
// j, the midpoints of the edges either side, the centroid.
std::array<Vec3, 4> baseRolePoints(const Mesh& base, uint32_t f, uint32_t j) {
    const std::span<const uint32_t> v = base.faceVertices(f);
    const std::size_t n = v.size();
    Vec3 centroid;
    for (const uint32_t i : v) {
        centroid += base.positions[i];
    }
    centroid = centroid / static_cast<float>(n);
    const Vec3 corner = base.positions[v[j]];
    const Vec3 next = base.positions[v[(j + 1) % n]];
    const Vec3 previous = base.positions[v[(j + n - 1) % n]];
    return {corner, (corner + next) * 0.5f, centroid, (previous + corner) * 0.5f};
}

// The (s, t) at which the bilinear patch `q` comes nearest `p` (Gauss-Newton from the
// centre), and how far that point is from `p`.
struct Inverse {
    Vec2 st;
    float distance = 0.0f;
};
Inverse inverseBilinear(const std::array<Vec3, 4>& q, Vec3 p, Vec2 start = {0.5f, 0.5f}) {
    Vec2 st = start;
    for (int iteration = 0; iteration < 12; ++iteration) {
        const Vec3 r = bilinear(q, st) - p;
        const Vec3 ds = (q[1] - q[0]) * (1 - st.y) + (q[2] - q[3]) * st.y;
        const Vec3 dt = (q[3] - q[0]) * (1 - st.x) + (q[2] - q[1]) * st.x;
        const float a = dot(ds, ds);
        const float b = dot(ds, dt);
        const float c = dot(dt, dt);
        const float det = a * c - b * b;
        if (!(std::abs(det) > 1e-30f)) {
            break;
        }
        const float g1 = dot(ds, r);
        const float g2 = dot(dt, r);
        const Vec2 step{(c * g1 - b * g2) / det, (a * g2 - b * g1) / det};
        st = st - step;
        if (dot(step, step) < 1e-14f) {
            break;
        }
    }
    return {st, length(bilinear(q, st) - p)};
}

// How far `st` lies outside the unit square (0 inside).
float outside(Vec2 st) { return std::max({0.0f, -st.x, st.x - 1.0f, -st.y, st.y - 1.0f}); }

// The base face whose level-1 children include level-1 face `child` (children of face f are
// faces [f.firstCorner, f.firstCorner + f.cornerCount)), if any.
std::optional<uint32_t> baseFaceOfChild(const Mesh& base, uint32_t child) {
    const auto after = std::upper_bound(base.faces.begin(), base.faces.end(), child,
                                        [](uint32_t c, const Face& face) { return c < face.firstCorner; });
    if (after == base.faces.begin()) {
        return std::nullopt;
    }
    const auto f = static_cast<uint32_t>((after - base.faces.begin()) - 1);
    const Face& face = base.faces[f];
    if (child >= face.firstCorner + face.cornerCount) {
        return std::nullopt;
    }
    return f;
}

std::optional<SurfaceAnchor> anchorOnBase(const Mesh& base, uint32_t f, Vec3 p) {
    const uint32_t n = base.faces[f].cornerCount;
    std::optional<SurfaceAnchor> best;
    float bestOutside = std::numeric_limits<float>::max();
    float bestDistance = std::numeric_limits<float>::max();
    for (uint32_t j = 0; j < n; ++j) {
        const Inverse found = inverseBilinear(baseRolePoints(base, f, j), p);
        const float out = outside(found.st);
        if (out < bestOutside || (out == bestOutside && found.distance < bestDistance)) {
            bestOutside = out;
            bestDistance = found.distance;
            const Vec2 st = clampUnit(found.st);
            best = SurfaceAnchor{f, j, st.x, st.y};
        }
    }
    return best;
}

} // namespace

std::size_t GuideCurves::pointCount() const {
    std::size_t count = 0;
    for (const GuideCurve& curve : curves) {
        count += curve.points.size();
    }
    return count;
}

bool GuideCurves::matches(const Mesh& base) const { return empty() || baseTopology == topologyHash(base); }

uint64_t topologyHash(const Mesh& base) {
    uint64_t hash = 14695981039346656037ull;
    const auto mix = [&hash](uint32_t value) {
        for (int byte = 0; byte < 4; ++byte) {
            hash ^= (value >> (8 * byte)) & 0xffu;
            hash *= 1099511628211ull;
        }
    };
    mix(base.vertexCount());
    for (uint32_t f = 0; f < base.faceCount(); ++f) {
        const std::span<const uint32_t> v = base.faceVertices(f);
        mix(static_cast<uint32_t>(v.size()));
        for (const uint32_t vertex : v) {
            mix(vertex);
        }
    }
    return hash == 0 ? 1 : hash;
}

std::optional<SurfaceAnchor> anchorAt(const MultiresMesh& mesh, std::size_t level, uint32_t face,
                                      const std::array<uint32_t, 3>& triangle, Vec3 barycentric) {
    if (level >= mesh.levelCount()) {
        return std::nullopt;
    }
    const Mesh& shown = mesh.level(level);
    if (face >= shown.faceCount()) {
        return std::nullopt;
    }
    for (const uint32_t v : triangle) {
        if (v >= shown.vertexCount()) {
            return std::nullopt;
        }
    }
    if (level == 0) {
        const Vec3 hit = shown.positions[triangle[0]] * barycentric.x +
                         shown.positions[triangle[1]] * barycentric.y +
                         shown.positions[triangle[2]] * barycentric.z;
        return anchorOnBase(shown, face, hit);
    }
    // Above the base every face is a quad, drawn as fan triangles (0, 1, 2) and (0, 2, 3).
    const std::span<const uint32_t> c = shown.faceVertices(face);
    if (c.size() != 4 || triangle[0] != c[0]) {
        return std::nullopt;
    }
    Vec2 uv;
    if (triangle[1] == c[1] && triangle[2] == c[2]) {
        uv = kCorner[1] * barycentric.y + kCorner[2] * barycentric.z;
    } else if (triangle[1] == c[2] && triangle[2] == c[3]) {
        uv = kCorner[2] * barycentric.y + kCorner[3] * barycentric.z;
    } else {
        return std::nullopt;
    }
    // The fan triangles are linear, the quad bilinear: they agree only on a parallelogram.
    // The quad's own (s, t) of the point, from the fan's as a start, is what evaluateAnchor
    // gives back on this level.
    const Vec3 p = shown.positions[triangle[0]] * barycentric.x +
                   shown.positions[triangle[1]] * barycentric.y +
                   shown.positions[triangle[2]] * barycentric.z;
    const std::array<Vec3, 4> q = {shown.positions[c[0]], shown.positions[c[1]], shown.positions[c[2]],
                                   shown.positions[c[3]]};
    const Inverse refined = inverseBilinear(q, p, uv);
    if (outside(refined.st) < 1e-3f) {
        uv = clampUnit(refined.st);
    }
    // Up to level 1: a face's parent on an all-quad level is face / 4, the child face % 4.
    uint32_t f = face;
    for (std::size_t k = level; k > 1; --k) {
        uv = bilinear(childCornersInParent(f % 4), uv);
        f /= 4;
    }
    const Mesh& base = mesh.base();
    const std::optional<uint32_t> baseFace = baseFaceOfChild(base, f);
    if (!baseFace) {
        return std::nullopt;
    }
    const Face& parent = base.faces[*baseFace];
    const uint32_t j = f - parent.firstCorner;
    const Vec2 st = clampUnit(ownToRoles(clampUnit(uv), vertexCorner(parent.cornerCount, j)));
    return SurfaceAnchor{*baseFace, j, st.x, st.y};
}

std::optional<AnchorPoint> evaluateAnchor(const MultiresMesh& mesh, std::size_t level,
                                          const SurfaceAnchor& anchor) {
    const Mesh& base = mesh.base();
    if (level >= mesh.levelCount() || anchor.face >= base.faceCount() ||
        anchor.corner >= base.faces[anchor.face].cornerCount) {
        return std::nullopt;
    }
    const Vec2 st{anchor.s, anchor.t};
    if (level == 0) {
        const std::array<Vec3, 4> q = baseRolePoints(base, anchor.face, anchor.corner);
        return AnchorPoint{bilinear(q, st), normalize(cross(q[2] - q[0], q[3] - q[1]))};
    }
    const Face& parent = base.faces[anchor.face];
    uint32_t f = parent.firstCorner + anchor.corner; // the level-1 child
    Vec2 uv = rolesToOwn(st, vertexCorner(parent.cornerCount, anchor.corner));
    for (std::size_t k = 1; k < level; ++k) {
        const Mesh& here = mesh.level(k);
        if (f >= here.faceCount()) {
            return std::nullopt;
        }
        const uint32_t j = childHolding(uv);
        uv = clampUnit(toChild(uv, j));
        f = here.faces[f].firstCorner + j;
    }
    const Mesh& shown = mesh.level(level);
    if (f >= shown.faceCount() || shown.faces[f].cornerCount != 4) {
        return std::nullopt;
    }
    const std::span<const uint32_t> c = shown.faceVertices(f);
    const std::array<Vec3, 4> q = {shown.positions[c[0]], shown.positions[c[1]], shown.positions[c[2]],
                                   shown.positions[c[3]]};
    return AnchorPoint{bilinear(q, uv), normalize(cross(q[2] - q[0], q[3] - q[1]))};
}

std::vector<std::vector<Vec3>> guidePolylines(const GuideCurves& guides, const MultiresMesh& mesh,
                                              std::size_t level) {
    std::vector<std::vector<Vec3>> lines;
    if (guides.empty() || !guides.matches(mesh.base())) {
        return lines;
    }
    for (const GuideCurve& curve : guides.curves) {
        std::vector<Vec3> line;
        line.reserve(curve.points.size());
        for (const SurfaceAnchor& anchor : curve.points) {
            if (const std::optional<AnchorPoint> point = evaluateAnchor(mesh, level, anchor)) {
                line.push_back(point->position);
            }
        }
        if (line.size() >= 2) {
            lines.push_back(std::move(line));
        }
    }
    return lines;
}

} // namespace cumadh
