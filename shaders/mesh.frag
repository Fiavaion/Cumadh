#version 450

// Matcap ("material capture") shading: the colour of a surface point is looked up in
// an image of a lit sphere, at the spot where the sphere has the same view-space
// normal. Lighting is baked into the image, so the look is cheap and camera-relative.
//
// The freeze overlay (MUDBOX_PARITY §7 "frozen shown as blue overlay with adjustable
// opacity"; ADR-014): frozen surface is tinted blue in proportion to its mask value and
// darkened in diagonal stripes, so it never reads by colour alone
// (.claude/rules/accessibility.md "No colour-only cues").

layout(constant_id = 0) const bool kOutputIsSrgb = false;

layout(set = 0, binding = 0) uniform sampler2D matcap;

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 viewRows[3];
    vec4 freezeOverlay; // x: opacity (0 hides it), y: stripe period in framebuffer pixels
} pc;

layout(location = 0) in vec3 viewNormal;
layout(location = 1) in float freeze;
layout(location = 0) out vec4 outColor;

const vec3 kFreezeBlue = vec3(0.18, 0.36, 0.95); // display (sRGB-encoded) colour
const float kFreezeTint = 0.7;    // how far a fully frozen, fully opaque overlay moves to blue
const float kStripeDarken = 0.45; // how much the stripes darken it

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
    float amount = clamp(freeze, 0.0, 1.0) * pc.freezeOverlay.x;
    if (amount > 0.0) {
        color = mix(color, kFreezeBlue, amount * kFreezeTint);
        float period = max(pc.freezeOverlay.y, 2.0);
        float stripe = step(0.5, fract((gl_FragCoord.x + gl_FragCoord.y) / period));
        color *= 1.0 - kStripeDarken * stripe * amount;
    }
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(color) : color, 1.0);
}
