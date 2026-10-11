#version 450

// The stencil overlay (render/stencil_overlay.h, MUDBOX_PARITY §5): one triangle that
// covers the whole framebuffer; the fragment shader finds the stencil texel under each
// pixel. No vertex buffer: the corners come from gl_VertexIndex.

void main() {
    const vec2 corner = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
