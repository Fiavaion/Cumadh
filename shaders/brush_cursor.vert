#version 450

// The brush cursor (render/renderer.h BrushCursor): a ring in screen space around the
// pointer whose radius is the brush Size (MUDBOX_PARITY §3 "Size is in screen pixels").
// A triangle strip of kSegments + 1 pairs of vertices, each pair on the inner and outer
// edge of the ring at one angle; the vertices come from gl_VertexIndex, no buffer.

const int kSegments = 96;
const float kTwoPi = 6.28318530718;

layout(push_constant) uniform Push {
    vec4 ring;     // x, y: centre in framebuffer pixels (y down); z: radius; w: half width
    vec4 viewport; // x, y: framebuffer size in pixels
    vec4 color;    // sRGB-encoded rgb, alpha
} pc;

void main() {
    const int segment = gl_VertexIndex / 2;
    const float side = (gl_VertexIndex % 2 == 0) ? -1.0 : 1.0; // inner or outer edge
    const float angle = kTwoPi * float(segment % kSegments) / float(kSegments);
    const float radius = max(pc.ring.z + side * pc.ring.w, 0.0);
    const vec2 pixel = pc.ring.xy + radius * vec2(cos(angle), sin(angle));
    // Vulkan clip space has y down, as the framebuffer does.
    gl_Position = vec4(pixel / pc.viewport.xy * 2.0 - 1.0, 0.0, 1.0);
}
