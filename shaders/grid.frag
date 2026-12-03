#version 450

layout(constant_id = 0) const bool kOutputIsSrgb = false;

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 params; // x: minor line spacing, y: half size of the quad, z: grid on, w: ground on
} pc;

layout(location = 0) in vec2 planePosition;
layout(location = 0) out vec4 outColor;
#ifdef CUMADH_NORMALS
// A filtered frame's normals (ADR-035; built twice, render/CMakeLists.txt). The pipeline
// blends this attachment as the colour, so alpha 0 leaves its cleared value: the grid is
// not a surface the filters shade.
layout(location = 1) out vec4 outNormal;
#endif

// Display colours (sRGB-encoded) and opacities.
const vec3 kGroundColor = vec3(0.30, 0.33, 0.38);
const float kGroundOpacity = 0.35;
const vec3 kMinorLineColor = vec3(0.50, 0.53, 0.58);
const float kMinorLineOpacity = 0.45;
const vec3 kMajorLineColor = vec3(0.68, 0.71, 0.76);
const float kMajorLineOpacity = 0.8;

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

// How much of this pixel a grid line covers, 0..1, for lines at integer `coord`.
// Dividing the distance to the nearest line by the screen-space rate of change
// (fwidth) gives a line about one pixel wide at any distance, anti-aliased. Where the
// cells shrink to a few pixels the lines fade out instead of turning into moire.
float lineCoverage(vec2 coord) {
    vec2 perPixel = max(fwidth(coord), vec2(1e-6));
    vec2 distanceInPixels = abs(fract(coord - 0.5) - 0.5) / perPixel;
    float line = 1.0 - min(min(distanceInPixels.x, distanceInPixels.y), 1.0);
    float cellsPerPixel = max(perPixel.x, perPixel.y);
    return line * (1.0 - smoothstep(0.1, 0.4, cellsPerPixel));
}

// "Over" compositing of a straight-alpha colour onto another.
vec4 over(vec4 top, vec4 bottom) {
    float alpha = top.a + bottom.a * (1.0 - top.a);
    vec3 rgb = alpha > 0.0 ? (top.rgb * top.a + bottom.rgb * bottom.a * (1.0 - top.a)) / alpha : vec3(0.0);
    return vec4(rgb, alpha);
}

void main() {
    float spacing = pc.params.x;
    float halfSize = pc.params.y;
    // Fade everything out towards the edge of the quad so it has no visible border.
    float fade = 1.0 - smoothstep(0.35, 1.0, length(planePosition) / halfSize);

    vec4 color = vec4(0.0);
    if (pc.params.w > 0.5) {
        color = vec4(kGroundColor, kGroundOpacity * fade);
    }
    if (pc.params.z > 0.5) {
        float minor = lineCoverage(planePosition / spacing) * kMinorLineOpacity;
        float major = lineCoverage(planePosition / (spacing * 10.0)) * kMajorLineOpacity;
        color = over(vec4(kMinorLineColor, minor * fade), color);
        color = over(vec4(kMajorLineColor, major * fade), color);
    }
    // Where nothing is drawn alpha is 0 and blending leaves the pixel unchanged. (No
    // `discard`: for Vulkan 1.3 glslc compiles it to demote-to-helper, which needs a
    // device feature this renderer does not otherwise use.)
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(color.rgb) : color.rgb, color.a);
#ifdef CUMADH_NORMALS
    outNormal = vec4(0.0);
#endif
}
