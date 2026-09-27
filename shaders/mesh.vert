#version 450

// Mesh surface, matcap shading (MUDBOX_PARITY §10: Matcap shading mode).
// Positions and normals come from separate vertex buffers (render/gpu_mesh.h).

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;

layout(push_constant) uniform Push {
    mat4 viewProjection;
    mat4 view; // world -> view; the camera has no scale, so it also rotates normals
} pc;

layout(location = 0) out vec3 viewNormal;

void main() {
    gl_Position = pc.viewProjection * vec4(inPosition, 1.0);
    viewNormal = mat3(pc.view) * inNormal;
}
