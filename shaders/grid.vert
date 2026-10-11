#version 450

// Ground plane and grid on the world XZ plane, y = 0 (MUDBOX_PARITY §10: grid, ground
// plane). One quad, two triangles; the vertices come from gl_VertexIndex, no buffer.

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 params; // x: minor line spacing, y: half size of the quad, z: grid on, w: ground on
} pc;

layout(location = 0) out vec2 planePosition;

const vec2 kCorners[6] = vec2[](vec2(-1.0, -1.0), vec2(1.0, -1.0), vec2(1.0, 1.0),
                                vec2(-1.0, -1.0), vec2(1.0, 1.0), vec2(-1.0, 1.0));

void main() {
    planePosition = kCorners[gl_VertexIndex] * pc.params.y;
    gl_Position = pc.viewProjection * vec4(planePosition.x, 0.0, planePosition.y, 1.0);
}
