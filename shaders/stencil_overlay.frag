#version 450

// The stencil overlay (render/stencil_overlay.h, MUDBOX_PARITY §5 "Stencils
// (screen-projected)"): the stencil's greyscale shown semi-transparently where it lies
// on screen, white where brushes act fully, black where they do not. The mapping from a
// framebuffer pixel to the image is sculpt/stencil.h's: uv = 0.5 + (p - centre).axes.

layout(constant_id = 0) const bool kOutputIsSrgb = false;

layout(set = 0, binding = 0) uniform sampler2D stencilImage;

layout(push_constant) uniform Push {
    vec4 centre; // xy: the image centre in framebuffer pixels (y down)
    vec4 axes;   // xy: u per pixel, zw: v per pixel
    vec4 params; // x: tile, y: invert, z: alpha
} pc;

layout(location = 0) out vec4 outColor;

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

void main() {
    const vec2 d = gl_FragCoord.xy - pc.centre.xy;
    const vec2 uv = vec2(0.5) + vec2(dot(d, pc.axes.xy), dot(d, pc.axes.zw));
    // Outside an untiled stencil nothing is drawn: alpha 0 (no `discard`, which SPIR-V
    // 1.6 turns into a capability the device is not asked for).
    const bool outside = any(lessThan(uv, vec2(0.0))) || any(greaterThan(uv, vec2(1.0)));
    const float alpha = pc.params.x < 0.5 && outside ? 0.0 : pc.params.z;
    float value = texture(stencilImage, uv).r; // the sampler repeats, for tiling
    if (pc.params.y > 0.5) {
        value = 1.0 - value;
    }
    const vec3 grey = vec3(value); // display (sRGB-encoded) grey
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(grey) : grey, alpha);
}
