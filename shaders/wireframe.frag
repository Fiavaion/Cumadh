#version 450

layout(constant_id = 0) const bool kOutputIsSrgb = false;

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 color; // sRGB-encoded rgb, alpha = opacity
} pc;

layout(location = 0) out vec4 outColor;

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main() {
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(pc.color.rgb) : pc.color.rgb, pc.color.a);
}
