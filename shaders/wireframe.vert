#version 450

// Wireframe overlay: the mesh's polygon edges as lines (MUDBOX_PARITY §10, §8 `W`).

layout(location = 0) in vec3 inPosition;

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 color; // sRGB-encoded rgb, alpha = opacity
} pc;

void main() {
    gl_Position = pc.viewProjection * vec4(inPosition, 1.0);
}
