#version 450

// Mesh surface for the lit (PBR) shading mode (MUDBOX_PARITY §10 "Lit (PBR)", ADR-018).
// Built twice (render/CMakeLists.txt): plain, and with CUMADH_UV for meshes with UVs, which
// adds the UV and tangent streams of their display vertices (render/display_vertices.h).

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in float inFreeze;
#ifdef CUMADH_UV
layout(location = 3) in vec2 inUv;
layout(location = 4) in vec4 inTangent; // xyz tangent, w handedness (MikkTSpace)
#endif

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 eye;           // xyz: eye position (perspective); w: 1 perspective, 0 orthographic
    vec4 towardViewer;  // xyz: -forward, the view direction of an orthographic camera
    vec4 freezeOverlay; // x: opacity (0 hides it), y: stripe period in framebuffer pixels
} pc;

layout(location = 0) out vec3 worldPosition;
layout(location = 1) out vec3 worldNormal;
layout(location = 2) out float freeze;
#ifdef CUMADH_UV
layout(location = 3) out vec2 uv;
layout(location = 4) out vec4 tangent;
#endif

void main() {
    gl_Position = pc.viewProjection * vec4(inPosition, 1.0);
    worldPosition = inPosition; // meshes are in world space
    worldNormal = inNormal;
    freeze = inFreeze;
#ifdef CUMADH_UV
    uv = inUv;
    tangent = inTangent;
#endif
}
