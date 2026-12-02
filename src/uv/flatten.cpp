#include "uv/flatten.h"

#include <Eigen/LU>
#include <Eigen/SparseCore>
#include <Eigen/SparseLU>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <unordered_map>
#include <utility>

namespace cumadh::uv {
namespace {

using SparseMatrix = Eigen::SparseMatrix<double>;
using Triplet = Eigen::Triplet<double>;
using Solver = Eigen::SparseLU<SparseMatrix, Eigen::COLAMDOrdering<int>>;

constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();
constexpr double kStretchCap = 10.0;

double cross2(Vec2 a, Vec2 b) { return static_cast<double>(a.x) * b.y - static_cast<double>(a.y) * b.x; }
double cross2(double ax, double ay, double bx, double by) { return ax * by - ay * bx; }

uint64_t directedKey(uint32_t a, uint32_t b) { return (static_cast<uint64_t>(a) << 32) | b; }

// The disk's boundary loop in order (faces on its left), or empty with `error` set.
std::vector<uint32_t> boundaryLoop(const FlattenInput& input, std::string& error) {
    std::unordered_map<uint64_t, uint32_t> directed;
    const std::size_t triangleCount = input.triangles.size() / 3;
    directed.reserve(3 * triangleCount);
    for (std::size_t t = 0; t < triangleCount; ++t) {
        for (int i = 0; i < 3; ++i) {
            const uint32_t a = input.triangles[3 * t + i];
            const uint32_t b = input.triangles[3 * t + (i + 1) % 3];
            if (!directed.emplace(directedKey(a, b), static_cast<uint32_t>(t)).second) {
                error = "the chart is not manifold or not consistently wound";
                return {};
            }
        }
    }
    std::vector<uint32_t> next(input.vertexCount, kNone);
    std::size_t boundaryEdges = 0;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        for (int i = 0; i < 3; ++i) {
            const uint32_t a = input.triangles[3 * t + i];
            const uint32_t b = input.triangles[3 * t + (i + 1) % 3];
            if (directed.count(directedKey(b, a)) != 0) {
                continue;
            }
            if (next[a] != kNone) {
                error = "the chart's boundary touches itself";
                return {};
            }
            next[a] = b;
            ++boundaryEdges;
        }
    }
    if (boundaryEdges < 3) {
        error = "the chart has no boundary (it is not cut open)";
        return {};
    }
    uint32_t start = kNone;
    for (uint32_t v = 0; v < input.vertexCount && start == kNone; ++v) {
        start = next[v] != kNone ? v : kNone;
    }
    std::vector<uint32_t> loop;
    for (uint32_t v = start; loop.size() <= boundaryEdges; v = next[v]) {
        loop.push_back(v);
        if (next[v] == start) {
            break;
        }
    }
    if (loop.size() != boundaryEdges) {
        error = "the chart has more than one boundary loop (it is not a disk)";
        return {};
    }
    return loop;
}

// Target length of every directed edge's undirected edge, from its triangle's target.
double targetLength(const FlattenInput& input, std::size_t t, int i) {
    const Vec2 d = input.targets[t][(i + 1) % 3] - input.targets[t][i];
    return std::sqrt(static_cast<double>(d.x) * d.x + static_cast<double>(d.y) * d.y);
}

bool connected(const FlattenInput& input) {
    std::vector<std::vector<uint32_t>> neighbours(input.vertexCount);
    for (std::size_t i = 0; i < input.triangles.size(); i += 3) {
        for (int k = 0; k < 3; ++k) {
            neighbours[input.triangles[i + k]].push_back(input.triangles[i + (k + 1) % 3]);
            neighbours[input.triangles[i + (k + 1) % 3]].push_back(input.triangles[i + k]);
        }
    }
    std::vector<uint8_t> seen(input.vertexCount, 0);
    std::vector<uint32_t> stack{0};
    seen[0] = 1;
    std::size_t reached = 1;
    while (!stack.empty()) {
        const uint32_t v = stack.back();
        stack.pop_back();
        for (const uint32_t w : neighbours[v]) {
            if (!seen[w]) {
                seen[w] = 1;
                ++reached;
                stack.push_back(w);
            }
        }
    }
    return reached == input.vertexCount;
}

// Tutte's embedding: the boundary on a circle (spaced by target edge length), the inner
// vertices each at the mean of their neighbours.
bool tutte(const FlattenInput& input, const std::vector<uint32_t>& loop, Eigen::MatrixX2d& uv) {
    const std::size_t triangleCount = input.triangles.size() / 3;
    std::unordered_map<uint64_t, double> lengths;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        for (int i = 0; i < 3; ++i) {
            lengths[directedKey(input.triangles[3 * t + i], input.triangles[3 * t + (i + 1) % 3])] =
                targetLength(input, t, i);
        }
    }
    std::vector<double> arc(loop.size() + 1, 0.0);
    for (std::size_t i = 0; i < loop.size(); ++i) {
        arc[i + 1] = arc[i] + std::max(lengths[directedKey(loop[i], loop[(i + 1) % loop.size()])], 1e-12);
    }
    const double total = arc.back();
    const double radius = total / (2.0 * std::numbers::pi);
    std::vector<uint8_t> onBoundary(input.vertexCount, 0);
    uv.setZero(input.vertexCount, 2);
    for (std::size_t i = 0; i < loop.size(); ++i) {
        const double angle = 2.0 * std::numbers::pi * arc[i] / total;
        uv(loop[i], 0) = radius * std::cos(angle);
        uv(loop[i], 1) = radius * std::sin(angle);
        onBoundary[loop[i]] = 1;
    }
    std::vector<uint32_t> inner(input.vertexCount, kNone);
    int innerCount = 0;
    for (uint32_t v = 0; v < input.vertexCount; ++v) {
        if (!onBoundary[v]) {
            inner[v] = static_cast<uint32_t>(innerCount++);
        }
    }
    if (innerCount == 0) {
        return true;
    }
    // Each undirected edge once: (a, b) with a < b, or a boundary edge seen one way.
    std::vector<std::pair<uint32_t, uint32_t>> edges;
    for (const auto& [key, length] : lengths) {
        const auto a = static_cast<uint32_t>(key >> 32);
        const auto b = static_cast<uint32_t>(key & 0xffffffffu);
        if (a < b || lengths.count(directedKey(b, a)) == 0) {
            edges.emplace_back(a, b);
        }
    }
    std::sort(edges.begin(), edges.end());
    std::vector<Triplet> entries;
    Eigen::MatrixX2d rhs = Eigen::MatrixX2d::Zero(innerCount, 2);
    for (const auto& [a, b] : edges) {
        for (const auto& [from, to] : {std::pair{a, b}, std::pair{b, a}}) {
            if (inner[from] == kNone) {
                continue;
            }
            entries.emplace_back(inner[from], inner[from], 1.0);
            if (inner[to] == kNone) {
                rhs.row(inner[from]) += uv.row(to);
            } else {
                entries.emplace_back(inner[from], inner[to], -1.0);
            }
        }
    }
    SparseMatrix matrix(innerCount, innerCount);
    matrix.setFromTriplets(entries.begin(), entries.end());
    Solver solver;
    solver.compute(matrix);
    if (solver.info() != Eigen::Success) {
        return false;
    }
    const Eigen::MatrixX2d solved = solver.solve(rhs);
    if (solver.info() != Eigen::Success || !solved.allFinite()) {
        return false;
    }
    for (uint32_t v = 0; v < input.vertexCount; ++v) {
        if (inner[v] != kNone) {
            uv.row(v) = solved.row(inner[v]);
        }
    }
    return true;
}

// Least-squares conformal maps (Lévy et al. 2002): the layout whose triangles are as close
// as they can be to similar copies of their targets, two boundary vertices pinned (the
// loop's first and the one halfway round it), then scaled to the targets' total area and
// turned over if it came out mirrored. It keeps long limbs open where Tutte's embedding
// squeezes them to nothing, but it may flip a few triangles.
bool lscm(const FlattenInput& input, const std::vector<uint32_t>& loop, Eigen::MatrixX2d& uv) {
    const std::size_t triangleCount = input.triangles.size() / 3;
    const uint32_t pinA = loop.front();
    const uint32_t pinB = loop[loop.size() / 2];
    std::vector<int> index(input.vertexCount, -1);
    int freeCount = 0;
    for (uint32_t v = 0; v < input.vertexCount; ++v) {
        if (v != pinA && v != pinB) {
            index[v] = freeCount++;
        }
    }
    const Eigen::Vector2d pinned[2] = {Eigen::Vector2d(0.0, 0.0), Eigen::Vector2d(1.0, 0.0)};
    // Unknowns: u of free vertex k at 2k, v at 2k + 1. Two rows per triangle (the real and
    // imaginary parts of sum_j m_j (u_j + i v_j), m_j = W_j / sqrt(2 area)).
    std::vector<Triplet> entries;
    Eigen::VectorXd rhs = Eigen::VectorXd::Zero(2 * static_cast<Eigen::Index>(triangleCount));
    for (std::size_t t = 0; t < triangleCount; ++t) {
        const std::array<Vec2, 3>& q = input.targets[t];
        const double area2 = cross2(q[1] - q[0], q[2] - q[0]);
        if (!(std::abs(area2) > 0.0)) {
            continue;
        }
        const double norm = 1.0 / std::sqrt(std::abs(area2));
        for (int j = 0; j < 3; ++j) {
            const Vec2 w = q[(j + 2) % 3] - q[(j + 1) % 3];
            const double re = w.x * norm;
            const double im = w.y * norm;
            const uint32_t v = input.triangles[3 * t + j];
            const auto row = static_cast<int>(2 * t);
            if (index[v] >= 0) {
                entries.emplace_back(row, 2 * index[v], re);
                entries.emplace_back(row, 2 * index[v] + 1, -im);
                entries.emplace_back(row + 1, 2 * index[v], im);
                entries.emplace_back(row + 1, 2 * index[v] + 1, re);
            } else {
                const Eigen::Vector2d& p = pinned[v == pinA ? 0 : 1];
                rhs(row) -= re * p.x() - im * p.y();
                rhs(row + 1) -= im * p.x() + re * p.y();
            }
        }
    }
    SparseMatrix a(2 * static_cast<Eigen::Index>(triangleCount), 2 * freeCount);
    a.setFromTriplets(entries.begin(), entries.end());
    const SparseMatrix normal = SparseMatrix(a.transpose()) * a;
    Solver solver;
    solver.compute(normal);
    if (solver.info() != Eigen::Success) {
        return false;
    }
    const Eigen::VectorXd solved = solver.solve(SparseMatrix(a.transpose()) * rhs);
    if (solver.info() != Eigen::Success || !solved.allFinite()) {
        return false;
    }
    uv.setZero(input.vertexCount, 2);
    for (uint32_t v = 0; v < input.vertexCount; ++v) {
        if (index[v] >= 0) {
            uv(v, 0) = solved(2 * index[v]);
            uv(v, 1) = solved(2 * index[v] + 1);
        } else {
            uv.row(v) = pinned[v == pinA ? 0 : 1].transpose();
        }
    }
    double uvArea = 0.0;
    double targetArea = 0.0;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        const uint32_t* tri = &input.triangles[3 * t];
        uvArea += 0.5 * cross2(uv(tri[1], 0) - uv(tri[0], 0), uv(tri[1], 1) - uv(tri[0], 1),
                               uv(tri[2], 0) - uv(tri[0], 0), uv(tri[2], 1) - uv(tri[0], 1));
        const std::array<Vec2, 3>& q = input.targets[t];
        targetArea += 0.5 * std::abs(cross2(q[1] - q[0], q[2] - q[0]));
    }
    if (!(std::abs(uvArea) > 0.0) || !(targetArea > 0.0)) {
        return false;
    }
    if (uvArea < 0.0) {
        uv.col(0) = -uv.col(0);
    }
    uv *= std::sqrt(targetArea / std::abs(uvArea));
    return true;
}

std::size_t flippedTriangles(const FlattenInput& input, const Eigen::MatrixX2d& uv) {
    std::size_t flipped = 0;
    for (std::size_t i = 0; i < input.triangles.size(); i += 3) {
        const uint32_t* tri = &input.triangles[i];
        flipped += cross2(uv(tri[1], 0) - uv(tri[0], 0), uv(tri[1], 1) - uv(tri[0], 1),
                          uv(tri[2], 0) - uv(tri[0], 0), uv(tri[2], 1) - uv(tri[0], 1)) <= 0.0
                       ? 1
                       : 0;
    }
    return flipped;
}

// The largest step along `direction` that keeps every triangle's signed area positive.
double maxSafeStep(const FlattenInput& input, const Eigen::MatrixX2d& uv, const Eigen::MatrixX2d& direction) {
    double limit = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < input.triangles.size(); i += 3) {
        const uint32_t a = input.triangles[i];
        const uint32_t b = input.triangles[i + 1];
        const uint32_t c = input.triangles[i + 2];
        const double e1x = uv(b, 0) - uv(a, 0), e1y = uv(b, 1) - uv(a, 1);
        const double e2x = uv(c, 0) - uv(a, 0), e2y = uv(c, 1) - uv(a, 1);
        const double d1x = direction(b, 0) - direction(a, 0), d1y = direction(b, 1) - direction(a, 1);
        const double d2x = direction(c, 0) - direction(a, 0), d2y = direction(c, 1) - direction(a, 1);
        // area(s) = c0 + c1 s + c2 s^2; c0 > 0 now.
        const double c0 = cross2(e1x, e1y, e2x, e2y);
        const double c1 = cross2(e1x, e1y, d2x, d2y) + cross2(d1x, d1y, e2x, e2y);
        const double c2 = cross2(d1x, d1y, d2x, d2y);
        double root = std::numeric_limits<double>::infinity();
        if (std::abs(c2) < 1e-300) {
            if (c1 < 0.0) {
                root = -c0 / c1;
            }
        } else {
            const double disc = c1 * c1 - 4.0 * c2 * c0;
            if (disc >= 0.0) {
                const double sq = std::sqrt(disc);
                for (const double r : {(-c1 - sq) / (2.0 * c2), (-c1 + sq) / (2.0 * c2)}) {
                    if (r > 0.0) {
                        root = std::min(root, r);
                    }
                }
            }
        }
        limit = std::min(limit, root);
    }
    return limit;
}

} // namespace

std::array<Vec2, 3> flatTriangle(Vec3 p0, Vec3 p1, Vec3 p2, float scale) {
    const Vec3 e1 = p1 - p0;
    const Vec3 e2 = p2 - p0;
    const float l1 = length(e1);
    if (!(l1 > 0.0f)) {
        return {Vec2{}, Vec2{}, Vec2{}};
    }
    const Vec3 x = e1 / l1;
    const float u2 = dot(e2, x);
    const float v2 = length(e2 - x * u2);
    return {Vec2{}, Vec2{l1 * scale, 0.0f}, Vec2{u2 * scale, v2 * scale}};
}

Flattened flatten(const FlattenInput& input, int iterations, bool preventFlips) {
    Flattened result;
    const std::size_t triangleCount = input.triangles.size() / 3;
    if (input.vertexCount < 3 || triangleCount == 0 || input.targets.size() != triangleCount ||
        input.triangles.size() != 3 * triangleCount) {
        result.error = "the chart is empty or malformed";
        return result;
    }
    for (const uint32_t v : input.triangles) {
        if (v >= input.vertexCount) {
            result.error = "the chart names a vertex it does not have";
            return result;
        }
    }
    const std::vector<uint32_t> loop = boundaryLoop(input, result.error);
    if (!result.ok()) {
        return result;
    }
    if (!connected(input)) {
        result.error = "the chart is not connected";
        return result;
    }
    // The start: LSCM; Tutte's embedding if LSCM cannot be solved. With `preventFlips`, from
    // a start with no flipped triangle every step keeps it so; else steps are taken whole.
    Eigen::MatrixX2d uv;
    bool flipFree = true;
    if (lscm(input, loop, uv)) {
        flipFree = preventFlips && flippedTriangles(input, uv) == 0;
    } else if (!tutte(input, loop, uv)) {
        result.error = "the starting layout could not be solved";
        return result;
    } else {
        flipFree = preventFlips;
    }

    // Cotangent weights of the targets (half the cotangent of the angle opposite each
    // edge); degenerate targets weigh nothing.
    std::vector<std::array<double, 3>> weights(triangleCount, {0.0, 0.0, 0.0});
    std::vector<Eigen::Matrix2d> inverseTarget(triangleCount, Eigen::Matrix2d::Zero());
    std::vector<double> targetArea(triangleCount, 0.0);
    double totalTargetArea = 0.0;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        const std::array<Vec2, 3>& q = input.targets[t];
        const double area2 = cross2(q[1] - q[0], q[2] - q[0]);
        targetArea[t] = 0.5 * std::abs(area2);
        totalTargetArea += targetArea[t];
        double longest = 0.0;
        for (int i = 0; i < 3; ++i) {
            const Vec2 e = q[(i + 1) % 3] - q[i];
            longest = std::max(longest, static_cast<double>(e.x) * e.x + static_cast<double>(e.y) * e.y);
        }
        if (!(std::abs(area2) > 1e-9 * longest)) {
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            const Vec2 a = q[(k + 1) % 3] - q[k];
            const Vec2 b = q[(k + 2) % 3] - q[k];
            const double cot =
                (static_cast<double>(a.x) * b.x + static_cast<double>(a.y) * b.y) / std::abs(area2);
            weights[t][k] = 0.5 * std::clamp(cot, -1e4, 1e4); // edge opposite corner k
        }
        Eigen::Matrix2d target;
        target << q[1].x - q[0].x, q[2].x - q[0].x, q[1].y - q[0].y, q[2].y - q[0].y;
        inverseTarget[t] = target.inverse();
    }
    if (!(totalTargetArea > 0.0)) {
        result.error = "the chart has no area";
        return result;
    }

    // The global step's matrix, the same every iteration; vertex `pinned` stays put (the
    // energy does not care where the chart is).
    const uint32_t pinned = input.triangles[0];
    const auto freeIndex = [pinned](uint32_t v) { return v < pinned ? v : v - 1; };
    const int freeCount = static_cast<int>(input.vertexCount) - 1;
    std::vector<Triplet> entries;
    double diagonal = 0.0;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        for (int k = 0; k < 3; ++k) {
            const uint32_t i = input.triangles[3 * t + (k + 1) % 3];
            const uint32_t j = input.triangles[3 * t + (k + 2) % 3];
            const double w = weights[t][k];
            if (w == 0.0) {
                continue;
            }
            diagonal += 2.0 * std::abs(w);
            for (const auto& [a, b] : {std::pair{i, j}, std::pair{j, i}}) {
                if (a == pinned) {
                    continue;
                }
                entries.emplace_back(freeIndex(a), freeIndex(a), w);
                if (b != pinned) {
                    entries.emplace_back(freeIndex(a), freeIndex(b), -w);
                }
            }
        }
    }
    // A whisper of each vertex's own position keeps the system solvable where degenerate
    // targets left a vertex unweighted.
    const double regulariser = 1e-9 * diagonal / static_cast<double>(input.vertexCount);
    for (int v = 0; v < freeCount; ++v) {
        entries.emplace_back(v, v, regulariser);
    }
    SparseMatrix matrix(freeCount, freeCount);
    matrix.setFromTriplets(entries.begin(), entries.end());
    Solver solver;
    solver.compute(matrix);
    if (solver.info() != Eigen::Success) {
        result.error = "the chart's system could not be factorised";
        return result;
    }

    Eigen::MatrixX2d rhs(freeCount, 2);
    Eigen::MatrixX2d next(input.vertexCount, 2);
    for (int iteration = 0; iteration < iterations; ++iteration) {
        // Local step: each triangle's closest rotation to its current map from its target.
        rhs.setZero();
        for (int v = 0; v < freeCount; ++v) {
            const uint32_t vertex = static_cast<uint32_t>(v < static_cast<int>(pinned) ? v : v + 1);
            rhs.row(v) = regulariser * uv.row(vertex);
        }
        for (std::size_t t = 0; t < triangleCount; ++t) {
            if (weights[t][0] == 0.0 && weights[t][1] == 0.0 && weights[t][2] == 0.0) {
                continue;
            }
            const uint32_t* tri = &input.triangles[3 * t];
            Eigen::Matrix2d current;
            current << uv(tri[1], 0) - uv(tri[0], 0), uv(tri[2], 0) - uv(tri[0], 0),
                uv(tri[1], 1) - uv(tri[0], 1), uv(tri[2], 1) - uv(tri[0], 1);
            const Eigen::Matrix2d jacobian = current * inverseTarget[t];
            const double angle = std::atan2(jacobian(1, 0) - jacobian(0, 1), jacobian(0, 0) + jacobian(1, 1));
            Eigen::Matrix2d rotation;
            rotation << std::cos(angle), -std::sin(angle), std::sin(angle), std::cos(angle);
            const std::array<Vec2, 3>& q = input.targets[t];
            for (int k = 0; k < 3; ++k) {
                const int i = (k + 1) % 3;
                const int j = (k + 2) % 3;
                const Eigen::Vector2d edge = rotation * Eigen::Vector2d(q[i].x - q[j].x, q[i].y - q[j].y);
                const double w = weights[t][k];
                // Row a: w (u_a - u_b) = w R (q_a - q_b); a pinned b's known position
                // moves to the right-hand side.
                if (tri[i] != pinned) {
                    rhs.row(freeIndex(tri[i])) += w * edge.transpose();
                    if (tri[j] == pinned) {
                        rhs.row(freeIndex(tri[i])) += w * uv.row(pinned);
                    }
                }
                if (tri[j] != pinned) {
                    rhs.row(freeIndex(tri[j])) -= w * edge.transpose();
                    if (tri[i] == pinned) {
                        rhs.row(freeIndex(tri[j])) += w * uv.row(pinned);
                    }
                }
            }
        }
        // Global step, then the line search that flips nothing.
        const Eigen::MatrixX2d solved = solver.solve(rhs);
        if (solver.info() != Eigen::Success || !solved.allFinite()) {
            result.error = "the chart's system could not be solved";
            return result;
        }
        for (uint32_t v = 0; v < input.vertexCount; ++v) {
            if (v == pinned) {
                next.row(v) = uv.row(v);
            } else {
                next.row(v) = solved.row(freeIndex(v));
            }
        }
        const Eigen::MatrixX2d direction = next - uv;
        const double step = flipFree ? std::min(1.0, 0.9 * maxSafeStep(input, uv, direction)) : 1.0;
        if (!(step > 1e-12)) {
            break;
        }
        uv += step * direction;
    }

    result.flipped = static_cast<uint32_t>(flippedTriangles(input, uv));
    result.uvs.resize(input.vertexCount);
    for (uint32_t v = 0; v < input.vertexCount; ++v) {
        result.uvs[v] = Vec2{static_cast<float>(uv(v, 0)), static_cast<float>(uv(v, 1))};
    }
    double totalUvArea = 0.0;
    std::vector<double> uvArea(triangleCount, 0.0);
    for (std::size_t t = 0; t < triangleCount; ++t) {
        const uint32_t* tri = &input.triangles[3 * t];
        uvArea[t] = 0.5 * std::max(cross2(uv(tri[1], 0) - uv(tri[0], 0), uv(tri[1], 1) - uv(tri[0], 1),
                                          uv(tri[2], 0) - uv(tri[0], 0), uv(tri[2], 1) - uv(tri[0], 1)),
                                   0.0);
        totalUvArea += uvArea[t];
    }
    result.areaLog.resize(triangleCount, 0.0f);
    double weighted = 0.0;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        if (targetArea[t] <= 0.0) {
            continue;
        }
        const double ratio = (uvArea[t] / totalUvArea) / (targetArea[t] / totalTargetArea);
        const double logRatio = std::log(std::max(ratio, 1e-12));
        result.areaLog[t] = static_cast<float>(logRatio);
        weighted += targetArea[t] * std::abs(logRatio);
    }
    result.meanAreaLog = weighted / totalTargetArea;
    // Sander's L2 stretch of the map from the chart back to the targets (the measure of
    // uv_metrics.h), at the chart's own overall scale: 1 is no stretch. Each triangle counts
    // for at most kStretchCap (a flipped one for that), so a few collapsed triangles do not
    // drown out the rest.
    const double scale2 = totalUvArea / totalTargetArea;
    double stretch = 0.0;
    for (std::size_t t = 0; t < triangleCount; ++t) {
        if (weights[t][0] == 0.0 && weights[t][1] == 0.0 && weights[t][2] == 0.0) {
            continue;
        }
        const uint32_t* tri = &input.triangles[3 * t];
        Eigen::Matrix2d current;
        current << uv(tri[1], 0) - uv(tri[0], 0), uv(tri[2], 0) - uv(tri[0], 0),
            uv(tri[1], 1) - uv(tri[0], 1), uv(tri[2], 1) - uv(tri[0], 1);
        const Eigen::Matrix2d jacobian = current * inverseTarget[t];
        const double det = jacobian.determinant() / scale2;
        const double frobenius2 = jacobian.squaredNorm() / scale2;
        stretch +=
            targetArea[t] * (det > 0.0 ? std::min(0.5 * frobenius2 / (det * det), kStretchCap * kStretchCap)
                                       : kStretchCap * kStretchCap);
    }
    result.stretch = std::sqrt(stretch / totalTargetArea);
    return result;
}

} // namespace cumadh::uv
