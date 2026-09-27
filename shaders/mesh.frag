#version 450

// Matcap ("material capture") shading: the colour of a surface point is looked up in
// an image of a lit sphere, at the spot where the sphere has the same view-space
// normal. Lighting is baked into the image, so the look is cheap and camera-relative.

layout(constant_id = 0) const bool kOutputIsSrgb = false;

layout(set = 0, binding = 0) uniform sampler2D matcap;

layout(location = 0) in vec3 viewNormal;
layout(location = 0) out vec4 outColor;

// The matcap holds display (sRGB-encoded) colours. An sRGB attachment re-encodes what
// we write, so for one we write linear values instead.
vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main() {
    float len = length(viewNormal);
    vec3 n = len > 1e-8 ? viewNormal / len : vec3(0.0, 0.0, 1.0);
    // The inside of an open mesh is shaded like the outside.
    if (!gl_FrontFacing) {
        n = -n;
    }
    // View-space x/y in [-1, 1] -> texture u/v in [0, 1]; image rows run downwards.
    vec2 uv = vec2(n.x, -n.y) * 0.495 + 0.5;
    vec3 color = texture(matcap, uv).rgb;
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(color) : color, 1.0);
}
