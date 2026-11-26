#pragma once

// A surface material: Mudbox's paint channels (MUDBOX_PARITY §9 "Channels: Diffuse,
// Specular, Gloss, Bump, Normal, Reflection, Emissive") and how the lit viewport (§10
// "Lit (PBR)") shades them (ARCHITECTURE ADR-018).
//
// The channels are kept as Mudbox names them, a specular/glossiness description, because
// that is what the material panel, the paint channels and the extracted maps speak. The
// viewport shades them with a physically based model, the specular/glossiness form of
// the GGX microfacet BRDF that glTF's KHR_materials_pbrSpecularGlossiness defines:
//
//   specular F0     = specular colour              (reflectance at normal incidence)
//   diffuse albedo  = diffuse colour * (1 - max(F0.r, F0.g, F0.b))   (energy left for it)
//   roughness       = 1 - glossiness               (perceptual; GGX alpha = roughness^2)
//
// so a white diffuse with a white specular reflects all light specularly and none
// diffusely, never more than came in. The metal/roughness model (base colour, metallic,
// roughness) that most other tools exchange is reached by toMetalRough / toSpecGloss
// below, which round-trip within float error wherever the forms overlap.
//
// The other channels:
//   Bump        a height texture; its slope tilts the shading normal. `amount` is the
//               height, in world units, of a texel value of 1. No texture: no effect.
//   Normal      a tangent-space normal map (MikkTSpace convention, X right, Y up in UV:
//               the convention of Blender, Maya and Mudbox's own extraction), mixed in by
//               `amount` (0 off, 1 as baked); `normalFlipGreen` reads Y-down maps
//               (DirectX convention). No texture: no effect.
//   Reflection  how much the environment is mirrored, 0..1, multiplying the specular
//               image-based light (Mudbox's reflection strength). 1 is physically plain.
//   Emissive    light the surface gives off, colour x `amount`, added to the result.
//
// Each channel is either a constant (`value`) or a texture (`texture`, a file path that
// may hold "<UDIM>" for a tile set, io/image/udim.h). A texture replaces the constant;
// its colour space follows the channel: the colour channels (diffuse, specular, emissive)
// take the image's own tag (8-bit files are usually sRGB), the data channels (gloss,
// bump, normal, reflection) are always read as linear values. Constant colours are linear
// RGB, as the shader uses them; the material panel converts what the user picks.
//
// Files: JSON, versioned (materialToJson / materialFromJson):
//   { "format": "cumadh-material", "version": 1, "name": "Clay",
//     "normalFlipGreen": false,
//     "channels": { "diffuse": { "enabled": true, "value": [0.45, 0.45, 0.45],
//                                "texture": "", "amount": 1 }, ... } }
// A channel missing from a file keeps its default, so files from an older Cumadh still load;
// a newer version, an unknown format or an invalid value is refused with a message.

#include "core/json/json.h"
#include "core/math/vec.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace cumadh {

// MUDBOX_PARITY §9 channels, in its order. Opacity and Incandescence are "should" there
// and not yet here.
enum class MaterialChannel : uint8_t { Diffuse, Specular, Gloss, Bump, Normal, Reflection, Emissive };
inline constexpr std::size_t kMaterialChannelCount = 7;

// "diffuse", "specular", "gloss", "bump", "normal", "reflection", "emissive".
const char* materialChannelId(MaterialChannel channel);
std::optional<MaterialChannel> materialChannelFromId(std::string_view id);
// Diffuse, Specular and Emissive hold colours (three values, sRGB-tagged textures decoded
// as sRGB); the others hold one value per texel, always linear.
bool isColourChannel(MaterialChannel channel);

struct MaterialChannelSlot {
    bool enabled = true;
    Vec3 value;          // linear; one-value channels use x (and keep y = z = x)
    std::string texture; // empty: the constant applies
    float amount = 1.0f; // bump depth, normal strength, emissive intensity; unused otherwise

    friend bool operator==(const MaterialChannelSlot&, const MaterialChannelSlot&) = default;
};

struct Material {
    std::string name = "Default";
    std::array<MaterialChannelSlot, kMaterialChannelCount> channels{};
    bool normalFlipGreen = false; // the normal map's Y points down in UV (DirectX convention)

    MaterialChannelSlot& channel(MaterialChannel c) { return channels[static_cast<std::size_t>(c)]; }
    const MaterialChannelSlot& channel(MaterialChannel c) const {
        return channels[static_cast<std::size_t>(c)];
    }

    friend bool operator==(const Material&, const Material&) = default;
};

// A neutral grey dielectric with a soft sheen: diffuse 0.45 (linear), specular 0.04 (the
// F0 of most non-metals), gloss 0.45, reflection 1; bump (height 0.02) and normal (strength
// 1) enabled but without a texture (no effect); emissive black.
Material defaultMaterial();

// ---- The shading model (see the top of this file) ------------------------------------

struct SpecGloss {
    Vec3 diffuse;
    Vec3 specular;
    float glossiness = 0.0f;
};

struct MetalRough {
    Vec3 baseColor;
    float metallic = 0.0f;
    float roughness = 1.0f;
};

// What the shader evaluates for a spec/gloss texel.
struct ShadingInputs {
    Vec3 diffuseAlbedo; // diffuse * (1 - max(specular))
    Vec3 f0;            // the specular colour
    float roughness = 1.0f;
};
ShadingInputs shadingInputs(const SpecGloss& material);

// The F0 a dielectric's specular has in the metal/roughness model.
inline constexpr float kDielectricF0 = 0.04f;

// Metal/roughness to spec/gloss: F0 = mix(0.04, base, metallic); diffuse albedo
// = base * (1 - 0.04) * (1 - metallic) (glTF's), returned as the spec/gloss diffuse that
// shadingInputs turns back into that albedo; glossiness = 1 - roughness.
SpecGloss toSpecGloss(const MetalRough& material);
// The inverse: metallic from the brightness of diffuse and specular (the quadratic that
// glTF's specular-glossiness converter solves), base colour blended between what the
// diffuse and the specular imply, roughness = 1 - glossiness. It undoes toSpecGloss
// exactly (to float error) for grey materials and for pure dielectrics and metals of any
// colour; for a coloured, partly metallic one metallic comes from perceived brightness
// and is close, not exact. Spec/gloss materials outside what metal/rough can express
// (a coloured dielectric specular) get the nearest description.
MetalRough toMetalRough(const SpecGloss& material);

// ---- Files ---------------------------------------------------------------------------

inline constexpr int kMaterialFormatVersion = 1;

json::Value materialToJson(const Material& material);
// Nothing (with `error`) if the document is not a Cumadh material of a version this Cumadh
// reads, or a value is invalid (not finite, negative, gloss or reflection above 1).
std::optional<Material> materialFromJson(const json::Value& document, std::string& error);

} // namespace cumadh
