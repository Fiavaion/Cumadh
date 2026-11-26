#pragma once

// Meshes for the topological symmetry tests (core/mesh/topological_mirror.h, PRD M2
// should-criterion "Topological symmetry works on a mirrored-but-asymmetric-UV head
// mesh") and a geometric mirror to check maps against. Everything is procedural: no
// scanned or third-party head is committed.

#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/mesh/primitives.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <map>
#include <tuple>
#include <vector>

namespace cumadh::test {

inline constexpr uint32_t kUnpaired = 0xffffffffu;

// The vertex whose position is `positions[v]` reflected across the plane through the
// origin normal to `axis`, within `tolerance`; kUnpaired where there is none. A grid of
// cells `tolerance` wide, searched with its neighbours, so no pairing is missed at a
// cell border. Independent of the code under test: it reads positions only.
inline std::vector<uint32_t> geometricMirror(const std::vector<Vec3>& positions, int axis, float tolerance) {
    using Key = std::tuple<int64_t, int64_t, int64_t>;
    const auto cell = [tolerance](float x) { return static_cast<int64_t>(std::floor(x / tolerance)); };
    std::multimap<Key, uint32_t> grid;
    for (uint32_t v = 0; v < positions.size(); ++v) {
        const Vec3 p = positions[v];
        grid.emplace(Key{cell(p.x), cell(p.y), cell(p.z)}, v);
    }
    std::vector<uint32_t> mirror(positions.size(), kUnpaired);
    for (uint32_t v = 0; v < positions.size(); ++v) {
        Vec3 r = positions[v];
        (axis == 0 ? r.x : axis == 1 ? r.y : r.z) *= -1.0f;
        float best = tolerance;
        for (int dx = -1; dx <= 1; ++dx) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dz = -1; dz <= 1; ++dz) {
                    const auto [first, last] =
                        grid.equal_range(Key{cell(r.x) + dx, cell(r.y) + dy, cell(r.z) + dz});
                    for (auto it = first; it != last; ++it) {
                        const float d = length(positions[it->second] - r);
                        if (d <= best) {
                            best = d;
                            mirror[v] = it->second;
                        }
                    }
                }
            }
        }
    }
    return mirror;
}

// A deterministic 32-bit LCG (no dependence on the standard library's engines).
class Lcg {
  public:
    explicit Lcg(uint32_t seed) : m_state(seed) {}
    uint32_t next() {
        m_state = m_state * 1664525u + 1013904223u;
        return m_state >> 8;
    }
    uint32_t below(uint32_t n) { return next() % n; }

  private:
    uint32_t m_state;
};

// Splits `face` into triangles around a new centre vertex (keeps the winding).
inline void pokeFace(const Mesh& from, uint32_t face, Mesh& to) {
    const std::span<const uint32_t> v = from.faceVertices(face);
    Vec3 centre;
    for (const uint32_t i : v) {
        centre += from.positions[i];
    }
    const uint32_t c = to.vertexCount();
    to.positions.push_back(centre / static_cast<float>(v.size()));
    for (std::size_t j = 0; j < v.size(); ++j) {
        to.addFace({v[j], v[(j + 1) % v.size()], c});
    }
}

struct HeadProxy {
    Mesh mesh;                   // shuffled numbering, asymmetric UVs
    std::vector<uint32_t> truth; // per vertex: its X mirror (from the unshuffled symmetric mesh)
    Edge centreEdge;             // an edge on the centre line, as a user would pick it
};

// A head-like mesh, mirrored in X and in nothing else, with:
//   topology  a quad sphere with the face and the crown poked into triangle fans (a
//             region symmetric in X only), so the only mirror is the X one;
//   shape     stretched tall, a nose, a narrower jaw (all symmetric in X);
//   numbering vertices and faces in a shuffled order, each face starting at a random
//             corner (so nothing in the numbering reflects the symmetry);
//   UVs       a cylindrical projection whose seam is off the centre line, plus a planar
//             island on the left cheek only: the UV layout is not mirrored.
// `posed`: the head is then bent to one side (positions no longer mirrored), which the
// topological map must not notice.
inline HeadProxy makeHeadProxy(uint32_t n, bool posed = false, uint32_t seed = 7) {
    const Mesh sphere = makeQuadSphere(n);
    Mesh head;
    head.positions = sphere.positions;
    for (uint32_t f = 0; f < sphere.faceCount(); ++f) {
        Vec3 c;
        for (const uint32_t v : sphere.faceVertices(f)) {
            c += sphere.positions[v];
        }
        c = c / 4.0f;
        const bool face = c.z > 0.35f && c.y > -0.45f && c.y < 0.3f;
        const bool crown = c.y > 0.75f;
        if (face || crown) {
            pokeFace(sphere, f, head);
        } else {
            head.addFace(sphere.faceVertices(f));
        }
    }
    const std::vector<uint32_t> truth = geometricMirror(head.positions, 0, 1e-5f);

    for (Vec3& p : head.positions) {
        p.y *= 1.2f;
        if (p.z > 0.0f) {
            p.z += 0.35f * std::exp(-(8.0f * p.x * p.x + 6.0f * (p.y + 0.05f) * (p.y + 0.05f)));
        }
        if (p.y < -0.3f) {
            p.x *= 0.85f;
        }
        if (posed) { // bend over to one side and turn the chin
            p.x += 0.25f * p.y * p.y + 0.12f * p.y;
            p.z += 0.1f * p.x * p.y;
        }
    }

    // Shuffle the numbering.
    Lcg rng(seed);
    const uint32_t count = head.vertexCount();
    std::vector<uint32_t> perm(count);
    for (uint32_t v = 0; v < count; ++v) {
        perm[v] = v;
    }
    for (uint32_t i = count - 1; i > 0; --i) {
        std::swap(perm[i], perm[rng.below(i + 1)]);
    }
    std::vector<uint32_t> faceOrder(head.faceCount());
    for (uint32_t f = 0; f < faceOrder.size(); ++f) {
        faceOrder[f] = f;
    }
    for (uint32_t i = static_cast<uint32_t>(faceOrder.size()) - 1; i > 0; --i) {
        std::swap(faceOrder[i], faceOrder[rng.below(i + 1)]);
    }

    HeadProxy result;
    result.mesh.positions.resize(count);
    for (uint32_t v = 0; v < count; ++v) {
        result.mesh.positions[perm[v]] = head.positions[v];
    }
    for (const uint32_t f : faceOrder) {
        const std::span<const uint32_t> v = head.faceVertices(f);
        const uint32_t start = rng.below(static_cast<uint32_t>(v.size()));
        std::vector<uint32_t> corners;
        for (std::size_t j = 0; j < v.size(); ++j) {
            corners.push_back(perm[v[(start + j) % v.size()]]);
        }
        result.mesh.addFace(corners);
    }
    result.truth.assign(count, kUnpaired);
    for (uint32_t v = 0; v < count; ++v) {
        if (truth[v] != kUnpaired) {
            result.truth[perm[v]] = perm[truth[v]];
        }
    }

    // Asymmetric UVs: a cylinder around Y with its seam at 0.37 of a turn from +X, and
    // a planar island for faces on the left cheek.
    for (uint32_t f = 0; f < result.mesh.faceCount(); ++f) {
        Vec3 c;
        const std::span<const uint32_t> v = result.mesh.faceVertices(f);
        for (const uint32_t i : v) {
            c += result.mesh.positions[i];
        }
        c = c / static_cast<float>(v.size());
        for (const uint32_t i : v) {
            const Vec3 p = result.mesh.positions[i];
            if (c.x < -0.3f && c.z > 0.0f) {
                result.mesh.uvs.push_back(Vec2{0.8f + 0.15f * p.z, 0.5f + 0.4f * p.y});
            } else {
                float u = std::atan2(p.z, p.x) / 6.2831853f + 0.37f;
                u -= std::floor(u);
                result.mesh.uvs.push_back(Vec2{0.7f * u, 0.5f + 0.4f * p.y});
            }
        }
    }

    // A centre-line edge: both ends are their own mirror.
    for (uint32_t f = 0; f < result.mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = result.mesh.faceVertices(f);
        for (std::size_t j = 0; j < v.size(); ++j) {
            const uint32_t a = v[j];
            const uint32_t b = v[(j + 1) % v.size()];
            if (result.truth[a] == a && result.truth[b] == b) {
                result.centreEdge = Edge{std::min(a, b), std::max(a, b)};
                return result;
            }
        }
    }
    return result;
}

} // namespace cumadh::test
