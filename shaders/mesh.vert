#version 450

// Mesh surface, matcap shading (MUDBOX_PARITY §10: Matcap shading mode), with the freeze
// overlay (§7, ADR-014). Positions, normals and the freeze mask come from separate
// vertex buffers (render/gpu_mesh.h).

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in float inFreeze;

layout(push_constant) uniform Push {
    mat4 viewProjection;
    // The world -> view rotation, by rows (the camera has no scale, so it also rotates
    // normals). Rows rather than a mat4 leave room for the overlay in 128 bytes.
    vec4 viewRows[3];
    vec4 freezeOverlay; // x: opacity (0 hides it), y: stripe period in framebuffer pixels
} pc;

layout(location = 0) out vec3 viewNormal;
layout(location = 1) out float freeze;

void main() {
    gl_Position = pc.viewProjection * vec4(inPosition, 1.0);
    viewNormal = vec3(dot(pc.viewRows[0].xyz, inNormal), dot(pc.viewRows[1].xyz, inNormal),
                      dot(pc.viewRows[2].xyz, inNormal));
    freeze = inFreeze;
}
