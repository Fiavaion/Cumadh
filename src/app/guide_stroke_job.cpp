#include "app/guide_stroke_job.h"

#include "core/bvh/level_bvh.h"
#include "core/multires/mirror_levels.h"
#include "core/multires/multires_mesh.h"
#include "core/scene/navigation.h"
#include "core/undo/guide_commands.h"
#include "remesh/closest_point.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace cumadh::app {
namespace {

// Pixels between the points cast along a stroke: dense enough that the curve's chords stay
// close to the surface, sparse enough that a long curve holds a few hundred points.
constexpr float kStepPixels = 4.0f;

// How far `p` is from the polyline through the stroke's samples (pixels).
float distanceToStroke(const std::vector<Vec2>& samples, Vec2 p) {
    float best = samples.empty() ? std::numeric_limits<float>::max() : length(p - samples.front());
    for (std::size_t i = 1; i < samples.size(); ++i) {
        const Vec2 a = samples[i - 1];
        const Vec2 ab = samples[i] - a;
        const float squared = dot(ab, ab);
        const float t = squared > 0.0f ? std::clamp(dot(p - a, ab) / squared, 0.0f, 1.0f) : 0.0f;
        best = std::min(best, length(p - (a + ab * t)));
    }
    return best;
}

} // namespace

GuideStrokeJob::GuideStrokeJob(std::shared_ptr<MultiresMesh> mesh, std::shared_ptr<GuideCurves> guides,
                               const Camera& camera, Mode mode, float eraseRadius,
                               sculpt::StrokeSymmetry symmetry,
                               std::function<void(std::vector<Vec3>)> preview)
    : m_mesh(std::move(mesh)), m_guides(std::move(guides)), m_camera(camera), m_mode(mode),
      m_eraseRadius(eraseRadius), m_symmetry(std::move(symmetry)), m_preview(std::move(preview)) {}

bool GuideStrokeJob::begin(WorkerPool& /*pool*/) {
    m_level = m_mesh->activeLevel();
    m_bvh = m_mesh->levelBvh(m_level);
    return m_bvh != nullptr && m_mesh->isCurrent(m_level);
}

void GuideStrokeJob::add(const input::PointerSample& sample, Vec2 viewportPixels) {
    const Vec2 pixel{sample.position.x, sample.position.y};
    m_viewport = viewportPixels;
    m_samples.push_back(pixel);
    ++m_stats.dabs;
    if (m_mode == Mode::Erase) {
        return;
    }
    if (m_last) {
        const Vec2 step = pixel - *m_last;
        const auto between = static_cast<int>(std::floor(length(step) / kStepPixels));
        for (int k = 1; k <= between; ++k) {
            drawAt(*m_last + step * (static_cast<float>(k) / static_cast<float>(between + 1)),
                   viewportPixels);
        }
    }
    drawAt(pixel, viewportPixels);
    m_last = pixel;
}

void GuideStrokeJob::drawAt(Vec2 pixel, Vec2 viewportPixels) {
    const std::optional<RayHit> hit =
        m_bvh->raycast(m_mesh->level(m_level), rayThroughPixel(m_camera, pixel, viewportPixels));
    if (!hit) {
        return; // off the surface: the curve goes on where the stroke comes back onto it
    }
    const std::optional<SurfaceAnchor> anchor =
        anchorAt(*m_mesh, m_level, hit->face, hit->triangle, hit->barycentric);
    if (!anchor || (!m_hits.empty() && m_hits.back().anchor == *anchor)) {
        return;
    }
    m_hits.push_back({*anchor, hit->point, hit->face, hit->triangle, hit->barycentric});
    ++m_stats.hits;
}

void GuideStrokeJob::flush(uint64_t /*sourceNs*/) {
    if (m_mode != Mode::Draw || !m_preview || m_hits.size() == m_previewed) {
        return;
    }
    m_previewed = m_hits.size();
    std::vector<Vec3> points;
    points.reserve(m_hits.size());
    for (const Hit& hit : m_hits) {
        points.push_back(hit.point);
    }
    m_preview(std::move(points));
}

std::unique_ptr<Command> GuideStrokeJob::finish(std::string /*label*/) {
    std::unique_ptr<Command> command = m_mode == Mode::Draw ? finishDraw() : finishErase();
    if (m_preview && m_mode == Mode::Draw) {
        m_preview({}); // the preview ends; the overlay shows the object's curves again
    }
    return command;
}

std::optional<SurfaceAnchor> GuideStrokeJob::anchorNear(Vec3 p) const {
    const remesh::ClosestPoint closest = remesh::closestPoint(*m_bvh, m_mesh->level(m_level), p);
    if (!closest.found) {
        return std::nullopt;
    }
    return anchorAt(*m_mesh, m_level, closest.face, closest.triangle, closest.barycentric);
}

GuideCurve GuideStrokeJob::mirrored() const {
    GuideCurve curve;
    const Mesh& level = m_mesh->level(m_level);
    const MirrorMap* map = nullptr;
    if (m_symmetry.mode == sculpt::SymmetryMode::Tangent ||
        m_symmetry.mode == sculpt::SymmetryMode::Topological) {
        if (!m_symmetry.topology) {
            return curve;
        }
        map = m_symmetry.topology->forLevel(*m_mesh, m_level);
        if (map == nullptr) {
            return curve;
        }
    }
    for (const Hit& hit : m_hits) {
        Vec3 image;
        if (map != nullptr) { // ADR-012 Tangent: the hit's triangle through the topological map
            bool mapped = true;
            for (int k = 0; k < 3; ++k) {
                const uint32_t partner = map->vertex[hit.triangle[static_cast<std::size_t>(k)]];
                if (partner == MirrorMap::kNone) {
                    mapped = false;
                    break;
                }
                const float weight = k == 0   ? hit.barycentric.x
                                     : k == 1 ? hit.barycentric.y
                                              : hit.barycentric.z;
                image += level.positions[partner] * weight;
            }
            if (!mapped) {
                continue;
            }
        } else {
            image = m_symmetry.plane.reflect(hit.point);
        }
        if (const std::optional<SurfaceAnchor> anchor = anchorNear(image);
            anchor && (curve.points.empty() || !(curve.points.back() == *anchor))) {
            curve.points.push_back(*anchor);
        }
    }
    return curve;
}

std::unique_ptr<Command> GuideStrokeJob::finishDraw() {
    if (m_hits.size() < 2) {
        return nullptr;
    }
    GuideCurves before = *m_guides;
    GuideCurves after = before.matches(m_mesh->base()) ? before : GuideCurves{};
    after.baseTopology = topologyHash(m_mesh->base());
    GuideCurve drawn;
    for (const Hit& hit : m_hits) {
        drawn.points.push_back(hit.anchor);
    }
    after.curves.push_back(std::move(drawn));
    if (m_symmetry.active()) {
        GuideCurve image = mirrored();
        if (image.points.size() >= 2) {
            after.curves.push_back(std::move(image));
            ++m_stats.mirroredDabs;
        }
    }
    *m_guides = after;
    return std::make_unique<GuideCurvesCommand>(*m_guides, std::move(before), std::move(after),
                                                kDrawGuideCurveLabel);
}

std::unique_ptr<Command> GuideStrokeJob::finishErase() {
    if (m_guides->empty() || !m_guides->matches(m_mesh->base())) {
        return nullptr;
    }
    const PixelProjection project(m_camera, m_viewport);
    GuideCurves after;
    after.baseTopology = m_guides->baseTopology;
    for (const GuideCurve& curve : m_guides->curves) {
        bool touched = false;
        for (const SurfaceAnchor& anchor : curve.points) {
            const std::optional<AnchorPoint> point = evaluateAnchor(*m_mesh, m_level, anchor);
            const std::optional<Vec2> pixel = point ? project(point->position) : std::nullopt;
            if (!pixel) {
                continue;
            }
            touched = distanceToStroke(m_samples, *pixel) <= m_eraseRadius;
            if (touched) {
                break;
            }
        }
        if (!touched) {
            after.curves.push_back(curve);
        }
    }
    if (after.curves.size() == m_guides->curves.size()) {
        return nullptr; // nothing erased: nothing to undo
    }
    if (after.curves.empty()) {
        after = GuideCurves{};
    }
    GuideCurves before = *m_guides;
    *m_guides = after;
    return std::make_unique<GuideCurvesCommand>(*m_guides, std::move(before), std::move(after),
                                                kEraseGuideCurvesLabel);
}

} // namespace cumadh::app
