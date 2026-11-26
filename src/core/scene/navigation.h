#pragma once

// Camera navigation from input deltas (MUDBOX_PARITY §2, PRD D8).
//
// These functions turn mouse motion measured in pixels into camera changes. They know
// nothing about buttons or modifier keys: which gesture a drag performs is decided by
// the navigation scheme (core/input/navigation_scheme.h), and the Qt layer only
// translates events. Keeping the maths here means it is unit-tested without a window.
//
// Screen conventions: pixel coordinates have their origin at the top-left of the
// viewport, +x to the right and +y down, as Qt reports them.

#include "core/math/bounds.h"
#include "core/math/ray.h"
#include "core/math/vec.h"
#include "core/scene/camera.h"

#include <optional>

namespace cumadh {

// Rates and directions. The defaults are Cumadh's reading of the Mudbox feel at default
// sensitivity; they are the first thing a side-by-side "feel" check tunes.
struct NavigationSettings {
    // §2 tumble: degrees of orbit per pixel of drag, horizontally and vertically.
    // 0.5 turns the model half a revolution over a 360-pixel drag.
    float tumbleDegreesPerPixel = 0.5f;
    // §2 dolly: the focus distance is multiplied by exp(-rate * pixels), so every pixel
    // of drag changes the distance by the same fraction (dolly slows near the model and
    // speeds up far away: it is proportional to the distance to the focus). 200 pixels
    // is one factor of e (about 2.7x).
    float dollyRatePerPixel = 0.005f;
    // §2 wheel: distance factor per wheel notch toward the model. Wheels that scroll
    // smoothly report fractions of a notch.
    float wheelZoomPerNotch = 0.9f;
    // §2 wheel: zoom toward the point under the cursor (true) or the view centre.
    bool wheelTowardCursor = true;
    // A press that moves less than this before release is a click, not a drag.
    float clickTolerancePixels = 3.0f;
};

// §2 tumble (Maya: Alt+LMB). Orbits the camera about its pivot (Camera::orbit): the
// pivot stays on the same pixel and at the same distance from the eye, and the focus
// distance does not change. With the pivot at the focus (after framing) the focus stays
// put. Dragging right turns the model to the right (the eye moves
// left); dragging down tilts its top toward the viewer (the eye rises). When the view
// is upside down the horizontal direction flips so the model still follows the cursor.
void tumble(Camera& camera, Vec2 dragPixels, const NavigationSettings& settings);

// §2 track (Maya: Alt+MMB). Pans in the view plane so the point under the cursor at the
// focus depth stays under the cursor. Focus and eye move together; the pivot, a world
// point, does not.
void track(Camera& camera, Vec2 dragPixels, float viewportHeightPixels);

// §2 dolly (Maya: Alt+RMB). Moves the eye toward or away from the focus (the view
// centre), which does not move; the pivot does not move either. Dragging right or up moves in; left or down
// moves out (`dragPixels.x - dragPixels.y` is the amount). The eye never reaches or passes the focus.
void dollyDrag(Camera& camera, Vec2 dragPixels, const NavigationSettings& settings);

// §2 wheel. `notches` > 0 (wheel forward) zooms in. With settings.wheelTowardCursor
// and a cursor position, the point under the cursor on the focus plane stays under the
// cursor, as when zooming toward it; otherwise the zoom is toward the view centre.
void wheelZoom(Camera& camera, float notches, std::optional<Vec2> cursorPixel, Vec2 viewportPixels,
               const NavigationSettings& settings);

// §2 orthographic presets: look along one world axis in orthographic projection.
void setOrthographicView(Camera& camera, ViewAxis axis);

// §2 `Space`: switches between perspective and orthographic, keeping the view.
void togglePerspective(Camera& camera);

// The ray through a pixel of the viewport (pixel centres at +0.5). For orthographic
// views the rays are parallel and start behind the eye, so they reach everything the
// view shows.
Ray rayThroughPixel(const Camera& camera, Vec2 pixel, Vec2 viewportPixels);

// The inverse of rayThroughPixel: the pixel (y down, as PointerSample) at which `point`
// appears in a viewport of `viewportPixels`. Set up once per camera and viewport, so
// that projecting each vertex of a dab costs a few dot products (the stencil of
// MUDBOX_PARITY §5 is looked up at each vertex's projected position). A point on or
// behind a perspective camera's eye plane has no pixel.
class PixelProjection {
  public:
    PixelProjection(const Camera& camera, Vec2 viewportPixels);

    std::optional<Vec2> operator()(Vec3 point) const;

    // The numbers operator() uses, for the GPU painter's port of it (paint/gpu_paint_pass.h).
    Vec3 eye() const { return m_eye; }
    Vec3 right() const { return m_right; }
    Vec3 up() const { return m_up; }
    Vec3 forward() const { return m_forward; }
    bool orthographic() const { return m_orthographic; }
    float halfWidth() const { return m_halfWidth; }
    float halfHeight() const { return m_halfHeight; }
    Vec2 size() const { return m_size; }

  private:
    Vec3 m_eye;
    Vec3 m_right;
    Vec3 m_up;
    Vec3 m_forward;
    bool m_orthographic = false;
    float m_halfWidth = 1.0f;  // the view's half width at unit depth (perspective) or at the eye
    float m_halfHeight = 1.0f; // the same, vertically
    Vec2 m_size{1.0f, 1.0f};   // the viewport in pixels, at least 1 x 1
};

// §2 tumble on object (Alt+MMB click): makes `point`, the surface under the cursor, the
// tumble pivot. As in Mudbox the view does not move: eye, focus, distance and angles
// are untouched, so the picture is the same until the next tumble, which orbits about
// the point and keeps it on its pixel.
//
// Orthographic views take the pivot the same way. An orthographic orbit about the
// pivot also keeps its view-space position, and the zoom (set by the focus distance)
// does not change, so the picked point stays under the cursor there too. Picking the
// pivot never switches the projection.
inline void setTumblePivot(Camera& camera, Vec3 point) { camera.pivot = point; }

// §2 `F` / `A`: frame a box. Keeps the view direction and projection; the pivot moves
// to the box centre with the focus.
inline void frameBox(Camera& camera, const Aabb& box, float aspect) { camera.frame(box, aspect); }

} // namespace cumadh
