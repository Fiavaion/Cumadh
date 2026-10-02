// Materials and light rigs (MUDBOX_PARITY §9, §10; ADR-018): the files and the shading
// model's conversions.

#include "core/json/json.h"
#include "core/material/light_rig.h"
#include "core/material/material.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cmath>
#include <string>

using Catch::Matchers::ContainsSubstring;
using Catch::Matchers::WithinAbs;
using cre::LightRig;
using cre::Material;
using cre::MaterialChannel;
using cre::Vec3;

namespace {

// Writes `value` as text and parses it back, as a file would go.
cre::json::Value throughText(const cre::json::Value& value) {
    std::string error;
    std::optional<cre::json::Value> parsed = cre::json::parse(cre::json::write(value), error);
    INFO(error);
    REQUIRE(parsed);
    return *parsed;
}

Material readMaterial(const cre::json::Value& document) {
    std::string error;
    std::optional<Material> material = cre::materialFromJson(document, error);
    INFO(error);
    REQUIRE(material);
    return *material;
}

std::string materialError(const std::string& text) {
    std::string error;
    std::optional<cre::json::Value> document = cre::json::parse(text, error);
    REQUIRE(document);
    CHECK_FALSE(cre::materialFromJson(*document, error));
    return error;
}

void checkNear(Vec3 a, Vec3 b, float tolerance) {
    INFO(Catch::Detail::stringify(a) << " vs " << Catch::Detail::stringify(b));
    CHECK_THAT(a.x, WithinAbs(b.x, tolerance));
    CHECK_THAT(a.y, WithinAbs(b.y, tolerance));
    CHECK_THAT(a.z, WithinAbs(b.z, tolerance));
}

} // namespace

TEST_CASE("Material: a JSON round trip keeps every field", "[material]") {
    Material material = cre::defaultMaterial();
    material.name = "Wet clay (é)";
    material.normalFlipGreen = true;
    material.channel(MaterialChannel::Diffuse) = {
        true, {0.6f, 0.3f, 0.125f}, "C:/maps/skin.<UDIM>.png", 1.0f};
    material.channel(MaterialChannel::Specular) = {true, {0.5f, 0.25f, 0.75f}, "", 1.0f};
    material.channel(MaterialChannel::Gloss) = {false, {0.875f, 0.875f, 0.875f}, "gloss.exr", 1.0f};
    material.channel(MaterialChannel::Bump) = {true, {0.0f, 0.0f, 0.0f}, "bump.tif", -0.03125f};
    material.channel(MaterialChannel::Normal) = {true, {0.0f, 0.0f, 0.0f}, "normal.<UDIM>.exr", 0.5f};
    material.channel(MaterialChannel::Reflection) = {true, {0.25f, 0.25f, 0.25f}, "", 1.0f};
    material.channel(MaterialChannel::Emissive) = {true, {2.0f, 1.0f, 0.0f}, "", 3.5f};
    CHECK(readMaterial(throughText(cre::materialToJson(material))) == material);
    CHECK(readMaterial(throughText(cre::materialToJson(cre::defaultMaterial()))) == cre::defaultMaterial());
}

TEST_CASE("Material: channel ids and colour channels", "[material]") {
    for (std::size_t i = 0; i < cre::kMaterialChannelCount; ++i) {
        const auto channel = static_cast<MaterialChannel>(i);
        CHECK(cre::materialChannelFromId(cre::materialChannelId(channel)) == channel);
    }
    CHECK_FALSE(cre::materialChannelFromId("opacity"));
    CHECK(cre::isColourChannel(MaterialChannel::Diffuse));
    CHECK(cre::isColourChannel(MaterialChannel::Specular));
    CHECK(cre::isColourChannel(MaterialChannel::Emissive));
    CHECK_FALSE(cre::isColourChannel(MaterialChannel::Gloss));
    CHECK_FALSE(cre::isColourChannel(MaterialChannel::Normal));
}

TEST_CASE("Material: a file without some channels keeps their defaults", "[material]") {
    std::string error;
    const auto document = cre::json::parse(R"({"format": "cre-material", "version": 1,
        "channels": {"gloss": {"value": 0.9}}})",
                                           error);
    REQUIRE(document);
    const Material material = readMaterial(*document);
    Material expected = cre::defaultMaterial();
    expected.channel(MaterialChannel::Gloss).value = {0.9f, 0.9f, 0.9f};
    CHECK(material == expected);
}

TEST_CASE("Material: other formats and versions and invalid values are refused", "[material]") {
    CHECK_THAT(materialError(R"({"format": "cre-lights", "version": 1})"),
               ContainsSubstring("not a material"));
    CHECK_THAT(materialError(R"({"format": "cre-material", "version": 2})"), ContainsSubstring("version"));
    CHECK_THAT(materialError(R"({"format": "cre-material", "version": 0})"), ContainsSubstring("version"));
    CHECK_THAT(
        materialError(R"({"format": "cre-material", "version": 1, "channels": {"gloss": {"value": 1.5}}})"),
        ContainsSubstring("between 0 and 1"));
    CHECK_THAT(
        materialError(
            R"({"format": "cre-material", "version": 1, "channels": {"diffuse": {"value": [1, -1, 0]}}})"),
        ContainsSubstring("0 or more"));
    CHECK_THAT(
        materialError(R"({"format": "cre-material", "version": 1, "channels": {"diffuse": {"value": 0.5}}})"),
        ContainsSubstring("three numbers"));
    CHECK_THAT(materialError(R"({"format": "cre-material", "version": 1, "channels": {"opacity": {}}})"),
               ContainsSubstring("unknown channel"));
    CHECK_THAT(
        materialError(R"({"format": "cre-material", "version": 1, "channels": {"bump": {"texture": 3}}})"),
        ContainsSubstring("file path"));
}

TEST_CASE("Material: spec gloss shading leaves the diffuse what the specular does not take", "[material]") {
    const cre::ShadingInputs inputs = cre::shadingInputs({{0.8f, 0.4f, 0.2f}, {0.04f, 0.5f, 0.1f}, 0.7f});
    checkNear(inputs.f0, {0.04f, 0.5f, 0.1f}, 0.0f);
    checkNear(inputs.diffuseAlbedo, Vec3{0.8f, 0.4f, 0.2f} * 0.5f, 1e-6f);
    CHECK_THAT(inputs.roughness, WithinAbs(0.3f, 1e-6f));
    // White specular: everything is reflected specularly.
    checkNear(cre::shadingInputs({{1.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, 1.0f}).diffuseAlbedo, {}, 0.0f);
}

TEST_CASE("Material: metal rough converts to spec gloss as glTF shades it", "[material]") {
    // glTF: F0 = mix(0.04, base, m), diffuse albedo = base x 0.96 x (1 - m).
    for (const float metallic : {0.0f, 0.25f, 0.6f, 1.0f}) {
        const cre::MetalRough source{{0.7f, 0.5f, 0.3f}, metallic, 0.35f};
        const cre::ShadingInputs inputs = cre::shadingInputs(cre::toSpecGloss(source));
        INFO("metallic " << metallic);
        checkNear(inputs.f0, Vec3{0.04f, 0.04f, 0.04f} * (1.0f - metallic) + source.baseColor * metallic,
                  1e-6f);
        checkNear(inputs.diffuseAlbedo, source.baseColor * (0.96f * (1.0f - metallic)), 1e-6f);
        CHECK_THAT(inputs.roughness, WithinAbs(0.35f, 1e-6f));
    }
}

TEST_CASE("Material: spec gloss to metal rough undoes the conversion", "[material]") {
    // Grey materials at any metallic, and coloured pure dielectrics and metals.
    for (const float metallic : {0.0f, 0.2f, 0.5f, 0.8f, 1.0f}) {
        for (const float base : {0.1f, 0.5f, 0.9f}) {
            const cre::MetalRough source{{base, base, base}, metallic, 0.6f};
            const cre::MetalRough back = cre::toMetalRough(cre::toSpecGloss(source));
            INFO("metallic " << metallic << ", base " << base);
            CHECK_THAT(back.metallic, WithinAbs(metallic, 2e-4f));
            checkNear(back.baseColor, source.baseColor, 2e-4f);
            CHECK_THAT(back.roughness, WithinAbs(0.6f, 1e-6f));
        }
    }
    for (const float metallic : {0.0f, 1.0f}) {
        const cre::MetalRough source{{0.9f, 0.6f, 0.2f}, metallic, 0.2f};
        const cre::MetalRough back = cre::toMetalRough(cre::toSpecGloss(source));
        INFO("metallic " << metallic);
        CHECK_THAT(back.metallic, WithinAbs(metallic, 2e-4f));
        checkNear(back.baseColor, source.baseColor, 2e-4f);
    }
    // A coloured, partly metallic one comes back close, shading nearly the same.
    const cre::MetalRough source{{0.9f, 0.6f, 0.2f}, 0.5f, 0.4f};
    const cre::MetalRough back = cre::toMetalRough(cre::toSpecGloss(source));
    CHECK_THAT(back.metallic, WithinAbs(0.5f, 0.05f));
}

TEST_CASE("Light rig: defaults and directions and a JSON round trip", "[material]") {
    const LightRig rig = cre::defaultLightRig();
    CHECK(rig.followCamera);
    CHECK(rig.toneMapping);
    CHECK(rig.environment.empty());
    for (const cre::DirectionalLight& light : rig.lights) {
        CHECK(light.enabled);
        CHECK(light.intensity > 0.0f);
    }
    checkNear(cre::lightDirection({true, 0.0f, 0.0f, {}, 1.0f}), {0.0f, 0.0f, 1.0f}, 1e-6f);
    checkNear(cre::lightDirection({true, 90.0f, 0.0f, {}, 1.0f}), {1.0f, 0.0f, 0.0f}, 1e-6f);
    checkNear(cre::lightDirection({true, 0.0f, 90.0f, {}, 1.0f}), {0.0f, 1.0f, 0.0f}, 1e-6f);
    checkNear(cre::lightDirection({true, 180.0f, 0.0f, {}, 1.0f}), {0.0f, 0.0f, -1.0f}, 1e-6f);

    LightRig changed = rig;
    changed.followCamera = false;
    changed.toneMapping = false;
    changed.exposure = -1.5f;
    changed.environment = "D:/hdri/studio.exr";
    changed.environmentRotationDegrees = 135.0f;
    changed.environmentIntensity = 0.25f;
    changed.light(cre::RigLight::Rim) = {false, -170.0f, 60.0f, {0.5f, 0.75f, 1.0f}, 4.0f};
    std::string error;
    const std::optional<LightRig> back =
        cre::lightRigFromJson(throughText(cre::lightRigToJson(changed)), error);
    INFO(error);
    REQUIRE(back);
    CHECK(*back == changed);
}

TEST_CASE("Light rig: other formats and invalid values are refused", "[material]") {
    const auto refused = [](const std::string& text) {
        std::string error;
        const auto document = cre::json::parse(text, error);
        REQUIRE(document);
        CHECK_FALSE(cre::lightRigFromJson(*document, error));
        return error;
    };
    CHECK_THAT(refused(R"({"format": "cre-material", "version": 1})"), ContainsSubstring("not a light rig"));
    CHECK_THAT(refused(R"({"format": "cre-lights", "version": 3})"), ContainsSubstring("version"));
    CHECK_THAT(refused(R"({"format": "cre-lights", "version": 1, "lights": {"top": {}}})"),
               ContainsSubstring("unknown light"));
    CHECK_THAT(refused(R"({"format": "cre-lights", "version": 1, "lights": {"key": {"intensity": -1}}})"),
               ContainsSubstring("intensity"));
    CHECK_THAT(refused(R"({"format": "cre-lights", "version": 1, "lights": {"key": {"elevation": 95}}})"),
               ContainsSubstring("elevation"));
    CHECK_THAT(refused(R"({"format": "cre-lights", "version": 1, "environment": {"intensity": -2}})"),
               ContainsSubstring("environment"));
}
