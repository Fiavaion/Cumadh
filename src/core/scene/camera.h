#pragma once

// The viewport camera: an orbit camera (MUDBOX_PARITY §2).
//
// The camera is stored the way a sculptor moves it, not as a matrix: a focus point (the
// look-at point at the centre of the view), a distance from it, and two angles. Tracking
// moves the focus, dollying changes the distance, and the eye position is derived from
// all of them. The view and projection matrices are computed on demand.
//
// Tumbling turns the camera about a separate pivot point. §2 calls it the "focus point
// (last framed / clicked)": framing puts it at the framed centre, and a "Tumble on
// object" click puts it on the surface under the cursor. As in Mudbox, setting the
// pivot does not move the view; the next tumble orbits eye and focus rigidly about it,
// so the picked point stays where it is on screen. The pivot is a world point: tracking
// and dollying do not move it. When the pivot is the focus (after framing), tumbling is
// the plain orbit about the view centre.
//
// Conventions: right-handed world, +Y up (as in Maya and Mudbox). The camera looks
// along its local -Z. Matrices are column-major (core/math/mat4.h) and target Vulkan
// clip space: +Y points down the screen, and depth is "reversed": the near plane maps
// to depth 1 and the far plane to 0, which spreads float depth precision evenly over
// the scene. A renderer using these matrices clears depth to 0 and tests GREATER.

#include "core/math/bounds.h"
#include "core/math/mat4.h"
#include "core/math/vec.h"

namespace cumadh {

enum class ProjectionMode { Perspective, Orthographic };

// The six axis-aligned views (MUDBOX_PARITY §2: orthographic presets). Each names the
// side of the model the camera looks at: Front looks from +Z towards -Z.
enum class ViewAxis { Front, Back, Left, Right, Top, Bottom };

struct Camera {
    Vec3 focus;                      // look-at point, at the centre of the view
    Vec3 pivot;                      // tumble centre (§2); a world point, not part of the view
    float distance = 5.0f;           // eye to focus, world units; > 0
    float yaw = 0.0f;                // radians about world +Y; 0 = looking along -Z
    float pitch = 0.0f;              // radians about the camera's right axis; < 0 looks down
    float fieldOfViewY = 0.6981317f; // vertical, radians (40 degrees)
    float nearClip = 0.01f;          // perspective near plane distance from the eye
    float farClip = 1000.0f;         // far plane distance from the eye
    ProjectionMode projection = ProjectionMode::Perspective;

    // Unit axes of the camera in world space.
    Vec3 forward() const;
    Vec3 right() const;
    Vec3 up() const;
    Vec3 eye() const { return focus - forward() * distance; }

    // World -> view space (eye at the origin, looking along -Z).
    Mat4 viewMatrix() const;
    // View -> Vulkan clip space for a viewport of the given width / height.
    // Orthographic views show the same area around the focus as the perspective view
    // at the focus distance, so switching projections keeps the model's size, and
    // dolly() zooms both. Their depth range is centred on the eye (-farClip..farClip),
    // so zooming in never clips the model.
    Mat4 projectionMatrix(float aspect) const;
    Mat4 viewProjection(float aspect) const { return projectionMatrix(aspect) * viewMatrix(); }

    // Height in world units of one pixel at the focus distance, for a viewport
    // `viewportHeightPixels` tall. Tracking by (dx, dy) pixels times this keeps the
    // point under the cursor under the cursor.
    float worldUnitsPerPixel(float viewportHeightPixels) const;

    // Navigation primitives for the navigation layer.
    //
    // Tumble: turns the camera by the angle deltas and moves eye and focus rigidly about
    // the pivot. The pivot keeps its view-space position, so it stays on the same pixel
    // (in both projections) and at the same distance from the eye; the distance to the
    // focus, and with it the orthographic zoom, does not change.
    void orbit(float yawDelta, float pitchDelta);
    void track(float rightDelta, float upDelta); // pan in the view plane, world units; pivot stays
    // Moves the eye along the view axis: distance *= factor (factor > 0). The dolly
    // target is the focus, the view centre, not the pivot: moving toward an off-centre
    // pivot would slide the picture sideways, which §2 does not describe for Alt+RMB.
    // The far plane moves out with the eye, so zooming out never loses the model (TD-005).
    void dolly(float factor);

    // Keeps the orientation and moves the camera so the whole box is in view, with the
    // focus and the pivot at its centre (§2: the pivot is the last framed point). Sets
    // the clip planes to suit the box's size. An empty box, or one that is not finite
    // (NaN or infinite coordinates, or too large to frame in floats), is treated as a
    // unit box at the origin.
    void frame(const Aabb& box, float aspect);

    // Looks along one world axis, keeping focus, distance and pivot (the view turns
    // about its centre). Does not change the projection; callers choose that (Mudbox
    // switches presets to orthographic).
    void setViewAxis(ViewAxis axis);
};

} // namespace cumadh
