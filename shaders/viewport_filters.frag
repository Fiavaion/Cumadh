#version 450

// The viewport filters' composite (MUDBOX_PARITY §10 "Ambient Occlusion (SSAO)", "Cavity";
// render/viewport_filters.h, ADR-035): multiplies the frame's surfaces by the filters'
// factor, before the overlays are drawn. The triangle lies on the far plane and is depth
// tested with "less" (reversed depth: 0 is far), so it reaches exactly the samples a surface
// covers: the background and the grid, which write no depth, never change, and multisampled
// silhouettes keep their background samples. (No `discard`: for Vulkan 1.3 glslc makes it
// demote-to-helper, a feature the device is not asked for; grid.frag.)
//
// Ambient occlusion is blurred over 4 x 4 pixels, the period of viewport_filters.comp's
// rotation pattern, weighting each texel down with its depth difference from this one, so
// occlusion does not bleed across a silhouette. Cavity is blurred the same way.
//
// The pipeline's blend is "scale" (gpu::GraphicsPipelineDesc::scaleBlend): result =
// destination x (source.rgb + source.a), so a factor f in 0..2 is written as
// rgb = min(f, 1), a = max(f - 1, 0): ridges can lighten as well as crevices darken.

layout(set = 0, binding = 0) uniform sampler2D filterMap;

layout(push_constant) uniform Push {
    vec4 params; // AO strength (0..1), AO radius in view units, AO on (1), unused
} pc;

layout(location = 0) out vec4 outColor;

void main() {
    const ivec2 size = textureSize(filterMap, 0);
    const ivec2 p = ivec2(gl_FragCoord.xy);
    const vec4 centre = texelFetch(filterMap, p, 0);
    // Both factors are blurred: AO for its rotation pattern, cavity so the steps of a coarse
    // mesh's interpolated normals (linear across each triangle) soften.
    const float radius = max(pc.params.y, 1e-6);
    vec2 sum = vec2(0.0);
    float weights = 0.0;
    for (int y = -2; y <= 1; ++y) {
        for (int x = -2; x <= 1; ++x) {
            const vec4 t = texelFetch(filterMap, clamp(p + ivec2(x, y), ivec2(0), size - 1), 0);
            const float w = t.a * max(0.0, 1.0 - abs(t.b - centre.b) / radius);
            sum += t.rg * w;
            weights += w;
        }
    }
    const vec2 blurred = weights > 0.0 ? sum / weights : vec2(1.0);
    float ao = 1.0;
    if (pc.params.z > 0.5) {
        // Squared: half the hemisphere open reads as a clear shadow, not a faint one.
        ao = mix(1.0, blurred.r * blurred.r, clamp(pc.params.x, 0.0, 1.0));
    }
    const float f = ao * (centre.a > 0.5 ? blurred.g : 1.0);
    const float darken = min(f, 1.0);
    outColor = vec4(darken, darken, darken, clamp(f - 1.0, 0.0, 1.0));
}
