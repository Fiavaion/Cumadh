#include "remesh/mesh_pieces.h"

#include <algorithm>
#include <cmath>
#include <numeric>

namespace cumadh::remesh {

MeshPieces findPieces(const Mesh& mesh) {
    // Union-find over the vertices, each face joining its corners.
    std::vector<uint32_t> parent(mesh.vertexCount());
    std::iota(parent.begin(), parent.end(), 0u);
    const auto root = [&parent](uint32_t v) {
        while (parent[v] != v) {
            parent[v] = parent[parent[v]];
            v = parent[v];
        }
        return v;
    };
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        for (std::size_t k = 1; k < v.size(); ++k) {
            const uint32_t a = root(v[0]);
            const uint32_t b = root(v[k]);
            if (a != b) {
                parent[std::max(a, b)] = std::min(a, b);
            }
        }
    }
    MeshPieces pieces;
    pieces.pieceOfVertex.assign(mesh.vertexCount(), MeshPieces::kNoPiece);
    std::vector<uint32_t> pieceOfRoot(mesh.vertexCount(), MeshPieces::kNoPiece);
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        for (const uint32_t v : mesh.faceVertices(f)) {
            uint32_t& piece = pieceOfRoot[root(v)];
            if (piece == MeshPieces::kNoPiece) {
                piece = pieces.count++;
            }
            pieces.pieceOfVertex[v] = piece;
        }
    }
    return pieces;
}

Mesh extractPiece(const Mesh& mesh, const MeshPieces& pieces, uint32_t piece) {
    Mesh out;
    std::vector<uint32_t> renumbered(mesh.vertexCount(), MeshPieces::kNoPiece);
    std::vector<uint32_t> corners;
    for (uint32_t f = 0; f < mesh.faceCount(); ++f) {
        const std::span<const uint32_t> v = mesh.faceVertices(f);
        if (v.empty() || pieces.pieceOfVertex[v[0]] != piece) {
            continue;
        }
        corners.clear();
        for (const uint32_t old : v) {
            if (renumbered[old] == MeshPieces::kNoPiece) {
                renumbered[old] = out.vertexCount();
                out.positions.push_back(mesh.positions[old]);
                if (!mesh.freeze.empty()) {
                    out.freeze.push_back(mesh.freeze[old]);
                }
            }
            corners.push_back(renumbered[old]);
        }
        out.addFace(corners);
    }
    return out;
}

Mesh joinPieces(std::span<const Mesh> parts) {
    Mesh out;
    const bool frozen =
        std::any_of(parts.begin(), parts.end(), [](const Mesh& m) { return !m.freeze.empty(); });
    std::vector<uint32_t> corners;
    for (const Mesh& part : parts) {
        const uint32_t first = out.vertexCount();
        out.positions.insert(out.positions.end(), part.positions.begin(), part.positions.end());
        if (frozen) {
            if (part.freeze.empty()) {
                out.freeze.resize(out.positions.size(), 0.0f);
            } else {
                out.freeze.insert(out.freeze.end(), part.freeze.begin(), part.freeze.end());
            }
        }
        for (uint32_t f = 0; f < part.faceCount(); ++f) {
            corners.clear();
            for (const uint32_t v : part.faceVertices(f)) {
                corners.push_back(first + v);
            }
            out.addFace(corners);
        }
    }
    return out;
}

std::vector<uint32_t> pieceTargets(std::span<const double> areas, uint32_t target, uint32_t minimum) {
    const std::size_t n = areas.size();
    if (n == 1) {
        return {std::max<uint32_t>(target, 1)};
    }
    minimum = std::max<uint32_t>(minimum, 1);
    std::vector<uint32_t> targets(n, minimum);
    std::vector<char> atMinimum(n, 0);
    // Each round gives the pieces not yet at the minimum their area's share of what the
    // others leave; any whose share falls below the minimum is held there and the round is
    // run again. Each round holds one piece more or ends, so it ends.
    for (;;) {
        double freeArea = 0.0;
        uint64_t held = 0;
        for (std::size_t i = 0; i < n; ++i) {
            if (atMinimum[i]) {
                held += minimum;
            } else {
                freeArea += std::max(areas[i], 0.0);
            }
        }
        if (held >= target || !(freeArea > 0.0)) {
            return targets; // every piece not held gets the minimum too
        }
        const double left = static_cast<double>(target - held);
        bool changed = false;
        for (std::size_t i = 0; i < n; ++i) {
            if (!atMinimum[i] && left * std::max(areas[i], 0.0) / freeArea < static_cast<double>(minimum)) {
                atMinimum[i] = 1;
                changed = true;
            }
        }
        if (!changed) {
            for (std::size_t i = 0; i < n; ++i) {
                if (!atMinimum[i]) {
                    targets[i] =
                        std::max(minimum, static_cast<uint32_t>(std::lround(left * areas[i] / freeArea)));
                }
            }
            return targets;
        }
    }
}

uint32_t retryTarget(uint32_t target, uint32_t asked, uint32_t got) {
    target = std::max<uint32_t>(target, 1);
    const uint64_t most = static_cast<uint64_t>(kMaxRetryFactor) * target;
    const uint64_t ask = got == 0 ? 2 * static_cast<uint64_t>(asked)
                                  : (static_cast<uint64_t>(asked) * target + got - 1) / got; // rounded up
    return static_cast<uint32_t>(std::clamp<uint64_t>(ask, target, most));
}

} // namespace cumadh::remesh
