#version 450

// Lit (PBR) shading (MUDBOX_PARITY §9 channels, §10 "Lit (PBR)", "Tone Mapping",
// "Lighting: 3-point default, IBL from EXR"; ADR-018).
//
// The material is Mudbox's specular/glossiness channels evaluated as the GGX microfacet
// BRDF (core/material/material.h): F0 = specular, diffuse albedo = diffuse x (1 - max F0),
// roughness = 1 - gloss (alpha = roughness^2), Smith height-correlated visibility,
// Schlick Fresnel; Lambert diffuse. Light: three directional lights, plus image-based
// light from the environment (render/ibl.h): nine SH coefficients of irradiance for the
// diffuse part, the GGX-prefiltered mip chain and the split-sum BRDF table for the
// specular part, scaled by the Reflection channel. Then exposure, tone mapping (Khronos
// PBR Neutral) or a clamp, and sRGB encoding. The freeze overlay (§7, ADR-014) is drawn as
// in the matcap shader, on the display colour.
//
// Built four times (render/CMakeLists.txt): with and without CUMADH_UV, and each with and
// without CUMADH_NORMALS, the variants for a frame with a viewport filter on (ADR-035), which
// also write the interpolated normal (not the bump or normal map's), in view space and
// encoded as n * 0.5 + 0.5, to a second colour attachment. With CUMADH_UV the channels may be textures, looked
// up per UDIM tile in a descriptor-indexed array (`nonuniformEXT`: the tile, and so the
// texture, can change from pixel to pixel), and the Bump and Normal channels perturb the
// normal: Bump by the surface gradient of its height (Mikkelsen 2010, "Bump Mapping
// Unparametrized Surfaces on the GPU"), Normal through the MikkTSpace tangent frame.

#ifdef CUMADH_UV
#extension GL_EXT_nonuniform_qualifier : require
#endif

layout(constant_id = 0) const bool kOutputIsSrgb = false;
layout(constant_id = 1) const int kMaxTextures = 16;

layout(set = 0, binding = 0) uniform Lighting {
    vec4 lightDirection[3]; // world space, towards the light; w: 1 if the light is on
    vec4 lightRadiance[3];  // colour x intensity
    vec4 sh[9];             // irradiance / pi, SH coefficients (render/ibl.h)
    vec4 environment;       // x cos(rotation), y sin(rotation), z intensity, w the last mip level
    vec4 exposure;          // x 2^EV, y tone mapping on (1) or a clamp (0)
    vec4 viewRows[3];       // the world -> view rotation, by rows (CUMADH_NORMALS)
} lighting;
layout(set = 0, binding = 1) uniform sampler2D environmentMap;
layout(set = 0, binding = 2) uniform sampler2D brdfLut;
layout(set = 0, binding = 3) uniform MaterialBlock {
    vec4 channelValue[7]; // the constants, linear (one-value channels in x)
    ivec4 channelInfo[7]; // x: the channel has textures
    vec4 amounts;         // x bump height, y normal strength, z emissive intensity, w flip green
    ivec4 tiles[175];     // channel c, tile t (0..99 = 1001..1100): texture index, -1 none
} material;
layout(set = 0, binding = 4) uniform sampler materialSampler;
layout(set = 0, binding = 5) uniform texture2D materialTextures[kMaxTextures];

layout(push_constant) uniform Push {
    mat4 viewProjection;
    vec4 eye;
    vec4 towardViewer;
    vec4 freezeOverlay;
} pc;

layout(location = 0) in vec3 worldPosition;
layout(location = 1) in vec3 worldNormal;
layout(location = 2) in float freeze;
#ifdef CUMADH_UV
layout(location = 3) in vec2 uv;
layout(location = 4) in vec4 tangent;
#endif
layout(location = 0) out vec4 outColor;
#ifdef CUMADH_NORMALS
layout(location = 1) out vec4 outNormal;
#endif

const float kPi = 3.14159265358979;
const int kDiffuse = 0;
const int kSpecular = 1;
const int kGloss = 2;
const int kBump = 3;
const int kNormal = 4;
const int kReflection = 5;
const int kEmissive = 6;

const vec3 kFreezeBlue = vec3(0.18, 0.36, 0.95); // as shaders/mesh.frag
const float kFreezeTint = 0.7;
const float kStripeDarken = 0.45;

vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}
vec3 linearToSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

// Khronos PBR Neutral tone mapping: colours below 0.8 pass almost unchanged (so a base
// colour reads as itself), highlights roll off towards white.
vec3 neutralToneMap(vec3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    float x = min(color.r, min(color.g, color.b));
    float offset = x < 0.08 ? x - 6.25 * x * x : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) {
        return color;
    }
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / peak;
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return mix(color, vec3(newPeak), g);
}

// A world direction in the environment's own frame (turned about +Y).
vec3 environmentDirection(vec3 d) {
    vec2 r = lighting.environment.xy;
    return vec3(r.x * d.x - r.y * d.z, d.y, r.y * d.x + r.x * d.z);
}

// render/ibl.h: u = 0.5 + atan2(x, -z) / 2pi, v = acos(y) / pi.
vec2 equirect(vec3 d) {
    return vec2(0.5 + atan(d.x, -d.z) / (2.0 * kPi), acos(clamp(d.y, -1.0, 1.0)) / kPi);
}

vec3 irradiance(vec3 n) {
    vec3 d = environmentDirection(n);
    vec3 e = lighting.sh[0].rgb * 0.282095 + lighting.sh[1].rgb * (0.488603 * d.y) +
             lighting.sh[2].rgb * (0.488603 * d.z) + lighting.sh[3].rgb * (0.488603 * d.x) +
             lighting.sh[4].rgb * (1.092548 * d.x * d.y) + lighting.sh[5].rgb * (1.092548 * d.y * d.z) +
             lighting.sh[6].rgb * (0.315392 * (3.0 * d.z * d.z - 1.0)) +
             lighting.sh[7].rgb * (1.092548 * d.x * d.z) + lighting.sh[8].rgb * (0.546274 * (d.x * d.x - d.y * d.y));
    return max(e, vec3(0.0));
}

float ggx(float nDotH, float alpha) {
    float a2 = alpha * alpha;
    float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    return a2 / (kPi * d * d);
}

float smithVisibility(float nDotV, float nDotL, float alpha) {
    float a2 = alpha * alpha;
    float v = nDotL * sqrt(nDotV * nDotV * (1.0 - a2) + a2);
    float l = nDotV * sqrt(nDotL * nDotL * (1.0 - a2) + a2);
    return 0.5 / max(v + l, 1e-6);
}

#ifdef CUMADH_UV
// The texture holding channel `channel` at `at` (UV), or -1: none, or a tile outside
// 1001..1100 or without an image.
int textureIndex(int channel, vec2 at) {
    if (material.channelInfo[channel].x == 0) {
        return -1;
    }
    vec2 tile = floor(at);
    if (tile.x < 0.0 || tile.x > 9.0 || tile.y < 0.0 || tile.y > 9.0) {
        return -1;
    }
    int i = channel * 100 + int(tile.x) + 10 * int(tile.y);
    return material.tiles[i >> 2][i & 3];
}

// The channel at `at`: its texture with explicit gradients (the branch is not uniform),
// or its constant. Image rows run down while V runs up, so V is negated (repeat
// addressing turns -v into 1 - fract(v) inside the tile). A texel's alpha is its
// coverage: a painted channel (ADR-019) is transparent where nothing was painted and
// shows `under` there (the channel's constant, or the unperturbed normal); an opaque
// texel replaces it exactly (t * 1 + under * 0).
vec3 channelAt(int channel, vec2 at, vec2 dx, vec2 dy, vec3 under) {
    int index = textureIndex(channel, at);
    if (index < 0) {
        return material.channelValue[channel].rgb;
    }
    vec4 t = textureGrad(sampler2D(materialTextures[nonuniformEXT(index)], materialSampler), vec2(at.x, -at.y),
                         vec2(dx.x, -dx.y), vec2(dy.x, -dy.y));
    return t.rgb * t.a + under * (1.0 - t.a);
}

vec3 channelAt(int channel, vec2 at, vec2 dx, vec2 dy) {
    return channelAt(channel, at, dx, dy, material.channelValue[channel].rgb);
}
#endif

void main() {
    float backFacing = gl_FrontFacing ? 1.0 : -1.0; // the inside of an open mesh: as the outside
    vec3 vertexNormal = worldNormal * backFacing;
    vec3 n = length(vertexNormal) > 1e-8 ? normalize(vertexNormal) : vec3(0.0, 0.0, 1.0);
#ifdef CUMADH_NORMALS
    outNormal = vec4(vec3(dot(lighting.viewRows[0].xyz, n), dot(lighting.viewRows[1].xyz, n),
                          dot(lighting.viewRows[2].xyz, n)) * 0.5 + 0.5,
                     1.0);
#endif
    vec3 v = pc.eye.w > 0.5 ? normalize(pc.eye.xyz - worldPosition) : pc.towardViewer.xyz;

    vec3 diffuse = material.channelValue[kDiffuse].rgb;
    vec3 specular = material.channelValue[kSpecular].rgb;
    float gloss = material.channelValue[kGloss].x;
    float reflection = material.channelValue[kReflection].x;
    vec3 emissive = material.channelValue[kEmissive].rgb;

#ifdef CUMADH_UV
    // Derivatives in uniform control flow, before any branch.
    vec2 dx = dFdx(uv);
    vec2 dy = dFdy(uv);
    vec3 dpdx = dFdx(worldPosition);
    vec3 dpdy = dFdy(worldPosition);
    diffuse = channelAt(kDiffuse, uv, dx, dy);
    specular = channelAt(kSpecular, uv, dx, dy);
    gloss = channelAt(kGloss, uv, dx, dy).r;
    reflection = channelAt(kReflection, uv, dx, dy).r;
    emissive = channelAt(kEmissive, uv, dx, dy);

    if (textureIndex(kNormal, uv) >= 0) {
        // MikkTSpace: B = sign x cross(N, T) from the interpolated, unnormalised N and T,
        // and the map's normal in that frame, normalised once.
        vec3 tn = channelAt(kNormal, uv, dx, dy, vec3(0.5, 0.5, 1.0)) * 2.0 - 1.0;
        tn.y *= material.amounts.w > 0.5 ? -1.0 : 1.0;
        tn.xy *= material.amounts.y;
        vec3 t = tangent.xyz * backFacing;
        vec3 b = tangent.w * cross(vertexNormal, t);
        vec3 mapped = tn.x * t + tn.y * b + tn.z * vertexNormal;
        n = length(mapped) > 1e-8 ? normalize(mapped) : n;
    }
    if (textureIndex(kBump, uv) >= 0) {
        float h = channelAt(kBump, uv, dx, dy).r;
        float hx = channelAt(kBump, uv + dx, dx, dy).r - h;
        float hy = channelAt(kBump, uv + dy, dx, dy).r - h;
        vec3 r1 = cross(dpdy, n);
        vec3 r2 = cross(n, dpdx);
        float det = dot(dpdx, r1);
        vec3 gradient = sign(det) * (hx * r1 + hy * r2);
        vec3 bumped = abs(det) * n - material.amounts.x * gradient;
        n = length(bumped) > 1e-12 ? normalize(bumped) : n;
    }
#endif

    float roughness = clamp(1.0 - gloss, 0.0, 1.0);
    float alpha = max(roughness * roughness, 0.002); // a point light needs a finite highlight
    vec3 f0 = specular;
    vec3 diffuseAlbedo = diffuse * (1.0 - min(1.0, max(f0.r, max(f0.g, f0.b))));
    float nDotV = clamp(dot(n, v), 1e-4, 1.0);

    vec3 color = vec3(0.0);
    for (int i = 0; i < 3; ++i) {
        if (lighting.lightDirection[i].w < 0.5) {
            continue;
        }
        vec3 l = lighting.lightDirection[i].xyz;
        float nDotL = dot(n, l);
        if (nDotL <= 0.0) {
            continue;
        }
        vec3 h = normalize(l + v);
        float nDotH = max(dot(n, h), 0.0);
        float vDotH = max(dot(v, h), 0.0);
        vec3 fresnel = f0 + (1.0 - f0) * pow(1.0 - vDotH, 5.0);
        vec3 specularBrdf = ggx(nDotH, alpha) * smithVisibility(nDotV, nDotL, alpha) * fresnel;
        // A light of intensity 1 on a white diffuse surface facing it shows 1.
        color += (diffuseAlbedo + kPi * specularBrdf) * lighting.lightRadiance[i].rgb * nDotL;
    }

    float environmentIntensity = lighting.environment.z;
    color += diffuseAlbedo * irradiance(n) * environmentIntensity;
    vec3 r = reflect(-v, n);
    vec3 prefiltered =
        textureLod(environmentMap, equirect(environmentDirection(r)), roughness * lighting.environment.w).rgb;
    vec2 ab = texture(brdfLut, vec2(nDotV, roughness)).rg;
    color += prefiltered * environmentIntensity * (f0 * ab.x + ab.y) * reflection;
    color += emissive * material.amounts.z;

    color *= lighting.exposure.x;
    color = lighting.exposure.y > 0.5 ? neutralToneMap(color) : color;
    vec3 display = linearToSrgb(clamp(color, 0.0, 1.0));

    float amount = clamp(freeze, 0.0, 1.0) * pc.freezeOverlay.x;
    if (amount > 0.0) {
        display = mix(display, kFreezeBlue, amount * kFreezeTint);
        float period = max(pc.freezeOverlay.y, 2.0);
        float stripe = step(0.5, fract((gl_FragCoord.x + gl_FragCoord.y) / period));
        display *= 1.0 - kStripeDarken * stripe * amount;
    }
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(display) : display, 1.0);
}
