#pragma once

// The stamp and stencil factors of a dab's weights (ARCHITECTURE §3):
//
//     w[v] = falloff(d / r) x stamp(uv) x stencil(screen(v)) x pressure x (1 - freeze[v])
//
// The stroke engine computes falloff x strength (x pressure, folded into the dab's
// strength) when it gathers a dab's vertices; once the dab's average normal and direction
// are known it hands the weights here, and DabAlpha multiplies each by
//   - stampWeight (stamp.h) when the brush uses a stamp (MUDBOX_PARITY §3 "Use Stamp", §5
//     "Stamps (alpha applied per dab)") and the stroke was given its image, and
//   - stencilWeight (stencil.h) at the vertex's projected screen position, through the
//     camera the stroke started with, when a stencil is active (§5 "Stencil modulates
//     any sculpt or paint tool by its greyscale at the projected point"): every brush.
// Both multiply, so they compose with the falloff and with the freeze factor the engine
// applies in the same expression.
//
// Randomness (§5 "Randomize rotation/scale/strength"): one StampRandom per stroke, seeded
// by the stroke's first dab (strokeSeed: where and when the stroke starts, as Spray's
// scatter), so a replayed stroke stamps the same and golden tests are reproducible.
// Every dab draws its four numbers (stamp.h). A symmetric dab's mirror copy draws none:
// it takes its primary's placement carried across the mirror (placeMirror), so the
// mirror side gets the mirror image of the primary's impression, jitter included. (A
// frame built afresh on the mirror side cannot be that image: its second axis is the
// cross product of the first two, which a reflection turns the other way.)
//
// No allocation: placing a dab fills a StampDabFrame and a PixelProjection, and modulate
// is a loop over the vertices it is given. The loop shares a large dab's vertices out
// over the stroke worker's pool (setPool, core/math/worker_pool.h): each weight is
// written by one thread from its own vertex alone, so the result is the same bits on any
// number of threads. A weight that is already 0 (outside the falloff, fully frozen) is
// left as it is: 0 x a factor in [0, 1] is 0. A stencil of opacity 0 multiplies by
// exactly 1 (stencil.h), so it is not looked up at all.

#include "core/math/vec.h"
#include "core/scene/camera.h"
#include "core/scene/navigation.h"
#include "sculpt/alpha_image.h"
#include "sculpt/stamp.h"
#include "sculpt/stencil.h"

#include <cstdint>
#include <memory>
#include <span>

namespace cumadh {
struct Mesh;
class WorkerPool;
} // namespace cumadh

namespace cumadh::sculpt {

struct Dab;

// The stencil a stroke is drawn through (MUDBOX_PARITY §5 "one active stencil at a
// time"): the viewport's, not the brush's. Active when it has an image and is enabled.
struct StrokeStencil {
    std::shared_ptr<const AlphaImage> image;
    StencilOptions options;     // `enabled`: shown and in use; opacity, invert, tile
    StencilPlacement placement; // in the viewport's pixels, as the stroke's samples

    bool active() const { return image != nullptr && options.enabled; }
};

// The per-stroke seed of the stamp's random numbers: where (bits of the screen position)
// and when the stroke's first dab is. The same expression seeds Spray's scatter.
uint64_t strokeSeed(const Dab& first);

class DabAlpha {
  public:
    // `stamp` with `stampImage`: the brush's stamp (unused unless stamp.enabled and the
    // image is given). `stencil`: the stroke's stencil. `camera`: the stroke's snapshot.
    DabAlpha(const StampOptions& stamp, std::shared_ptr<const AlphaImage> stampImage, StrokeStencil stencil,
             const Camera& camera);

    // Whether there is anything to multiply by.
    bool active() const { return m_stampOn || m_stencilOn; }
    // Whether the stencil multiplies (active with an opacity above 0).
    bool stencilOn() const { return m_stencilOn; }
    // Whether the stamp multiplies (enabled, with an image).
    bool stampOn() const { return m_stampOn; }

    // The threads modulate shares large dabs with (not owned; null: the calling thread
    // alone). The results are the same either way.
    void setPool(WorkerPool* pool) { m_pool = pool; }

    // Seeds the stamp's generator from the stroke's first dab (once; later calls do nothing).
    void seed(const Dab& first);

    // Places the stamp for a dab with this geometry (drawing its four random numbers) and
    // the stencil's projection for a viewport of `viewportPixels`.
    void place(const StampDabGeometry& geometry, Vec2 viewportPixels);
    // A symmetric dab's mirror copy: the last place()d stamp moved to `centre` with its
    // axes replaced by the mirror images of stampFrame().axisU and axisV.
    void placeMirror(Vec3 centre, Vec3 axisU, Vec3 axisV);
    const StampDabFrame& stampFrame() const { return m_frame; }

    // weights[i] *= factor(level, vertices[i]). With `beforeStencil` (as long as
    // `weights`), also beforeStencil[i] = the weight times the stamp alone: topological
    // symmetry carries that to each partner, which takes its own pixel's stencil value
    // (symmetric_dabs.h).
    void modulate(const Mesh& level, std::span<const uint32_t> vertices, std::span<float> weights,
                  std::span<float> beforeStencil = {}) const;
    // stamp(level.positions[vertex]) x stencil(its pixel), as placed; 1 when inactive.
    float factor(const Mesh& level, uint32_t vertex) const;
    // The same at world position `p`: what a paint dab asks for each texel (paint/
    // paint_stroke.h). Thread-safe, like modulate.
    float factorAt(Vec3 p) const;
    // stencil(the vertex's pixel), as placed; 1 when the stencil is off.
    float stencilFactor(const Mesh& level, uint32_t vertex) const;

  private:
    float stencilAt(Vec3 p) const;

    StampOptions m_stamp;
    std::shared_ptr<const AlphaImage> m_stampImage;
    StrokeStencil m_stencil;
    Camera m_camera;
    bool m_stampOn = false;
    bool m_stencilOn = false;
    bool m_seeded = false;
    StampRandom m_random{0};
    StampDabFrame m_frame;
    StencilFrame m_stencilFrame;
    PixelProjection m_projection;
    WorkerPool* m_pool = nullptr;
};

} // namespace cumadh::sculpt
