#version 450

// Matcap ("material capture") shading: the colour of a surface point is looked up in
// an image of a lit sphere, at the spot where the sphere has the same view-space
// normal. Lighting is baked into the image, so the look is cheap and camera-relative.
//
// Flat shading (§10 "Flat"; push constant freezeOverlay.z = 1) shows each triangle as one
// facet: its normal from the screen-space derivatives of the view position (no vertex
// stream of its own), lit as the default clay matcap is lit (render/matcap.cpp, Clay), so
// it reads as faceted clay whichever matcap is chosen.
//
// Built twice (render/CMakeLists.txt): with CUMADH_NORMALS, for a frame with a viewport filter
// on (ADR-035), it also writes the normal it shades with, in view space and encoded as
// n * 0.5 + 0.5, to a second colour attachment: the facet's in Flat, the interpolated one
// (turned towards the viewer on a back face) otherwise.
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
    vec4 freezeOverlay; // x: opacity (0 hides it), y: stripe period in framebuffer pixels, z: flat
} pc;

layout(location = 0) in vec3 viewNormal;
layout(location = 1) in float freeze;
layout(location = 2) in vec3 viewAxesPosition;
layout(location = 0) out vec4 outColor;
#ifdef CUMADH_NORMALS
layout(location = 1) out vec4 outNormal;
#endif

const vec3 kFreezeBlue = vec3(0.18, 0.36, 0.95); // display (sRGB-encoded) colour
const float kFreezeTint = 0.7;    // how far a fully frozen, fully opaque overlay moves to blue
const float kStripeDarken = 0.45; // how much the stripes darken it

// The matcap holds display (sRGB-encoded) colours. An sRGB attachment re-encodes what
// we write, so for one we write linear values instead.
vec3 srgbToLinear(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}

vec3 linearToSrgb(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), c));
}

// The clay matcap's shading (render/matcap.cpp, shade() with the Clay look), in linear light.
vec3 clay(vec3 n) {
    const vec3 albedo = vec3(0.52, 0.47, 0.42);
    const vec3 keyLight = normalize(vec3(-0.45, 0.6, 0.66));
    const vec3 fillLight = normalize(vec3(0.8, -0.15, 0.55));
    float key = max((dot(n, keyLight) + 0.35) / 1.35, 0.0);
    float fill = max(dot(n, fillLight), 0.0);
    float sky = 0.5 + 0.5 * n.y;
    float diffuse = 0.95 * key + 0.22 * fill + 0.16 * sky;
    vec3 halfway = normalize(keyLight + vec3(0.0, 0.0, 1.0));
    float specular = 0.18 * pow(max(dot(n, halfway), 0.0), 24.0);
    float rim = 0.10 * pow(1.0 - max(n.z, 0.0), 3.0);
    return albedo * diffuse + vec3(specular) + rim * vec3(0.9, 0.95, 1.0);
}

void main() {
    vec3 color;
    vec3 n;
    if (pc.freezeOverlay.z > 0.5) {
        // Screen x runs along view +x and screen y (down) along view -y, so dy x dx faces the
        // camera on either side of the triangle.
        vec3 facet = cross(dFdy(viewAxesPosition), dFdx(viewAxesPosition));
        float facetLength = length(facet);
        n = facetLength > 1e-20 ? facet / facetLength : vec3(0.0, 0.0, 1.0);
        color = linearToSrgb(clamp(clay(n), 0.0, 1.0)); // display colours, as the matcap holds
    } else {
        float len = length(viewNormal);
        n = len > 1e-8 ? viewNormal / len : vec3(0.0, 0.0, 1.0);
        // The inside of an open mesh is shaded like the outside.
        if (!gl_FrontFacing) {
            n = -n;
        }
        // View-space x/y in [-1, 1] -> texture u/v in [0, 1]; image rows run downwards.
        vec2 uv = vec2(n.x, -n.y) * 0.495 + 0.5;
        color = texture(matcap, uv).rgb;
    }
#ifdef CUMADH_NORMALS
    outNormal = vec4(n * 0.5 + 0.5, 1.0);
#endif
    float amount = clamp(freeze, 0.0, 1.0) * pc.freezeOverlay.x;
    if (amount > 0.0) {
        color = mix(color, kFreezeBlue, amount * kFreezeTint);
        float period = max(pc.freezeOverlay.y, 2.0);
        float stripe = step(0.5, fract((gl_FragCoord.x + gl_FragCoord.y) / period));
        color *= 1.0 - kStripeDarken * stripe * amount;
    }
    outColor = vec4(kOutputIsSrgb ? srgbToLinear(color) : color, 1.0);
}
