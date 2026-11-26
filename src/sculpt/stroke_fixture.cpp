#include "sculpt/stroke_fixture.h"

#include "core/json/format_name.h"
#include "core/json/json.h"
#include "core/multires/multires_mesh.h"
#include "sculpt/json_number.h"

#include <array>
#include <bit>
#include <charconv>
#include <cmath>
#include <utility>

namespace cumadh::sculpt {
namespace {

constexpr std::string_view kFormat = "cumadh-stroke-fixture";
constexpr double kVersion = 1;

// Shortest round-trip text of a float, or of a double.
std::string floatText(float value) {
    char buffer[32];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, value);
    return std::string(buffer, result.ptr);
}
std::string doubleText(double value) {
    char buffer[32];
    const std::to_chars_result result = std::to_chars(buffer, buffer + sizeof buffer, value);
    return std::string(buffer, result.ptr);
}

json::Value vec3Json(Vec3 v) {
    return json::Array{shortestDecimal(v.x), shortestDecimal(v.y), shortestDecimal(v.z)};
}

bool readNumber(const json::Value& object, std::string_view key, double& out, std::string& error) {
    const json::Value* value = object.find(key);
    if (value == nullptr || !value->isNumber() || !std::isfinite(value->asNumber())) {
        error = "\"" + std::string(key) + "\" must be a finite number";
        return false;
    }
    out = value->asNumber();
    return true;
}

bool readFloat(const json::Value& object, std::string_view key, float& out, std::string& error) {
    double number = 0.0;
    if (!readNumber(object, key, number, error)) {
        return false;
    }
    out = static_cast<float>(number);
    return true;
}

// An array of exactly `size` finite numbers.
bool readRow(const json::Value& value, std::size_t size, double* out) {
    if (!value.isArray() || value.asArray().size() != size) {
        return false;
    }
    for (std::size_t i = 0; i < size; ++i) {
        const json::Value& item = value.asArray()[i];
        if (!item.isNumber() || !std::isfinite(item.asNumber())) {
            return false;
        }
        out[i] = item.asNumber();
    }
    return true;
}

bool readVec3(const json::Value& object, std::string_view key, Vec3& out, std::string& error) {
    const json::Value* value = object.find(key);
    double v[3] = {};
    if (value == nullptr || !readRow(*value, 3, v)) {
        error = "\"" + std::string(key) + "\" must be an array of three numbers";
        return false;
    }
    out = Vec3{static_cast<float>(v[0]), static_cast<float>(v[1]), static_cast<float>(v[2])};
    return true;
}

// "stencil": { "options": {...}, "placement": { "centre": [x, y], "angle": a, "scale": s } }.
bool readStencil(const json::Value& object, StrokeStencil& stencil, std::string& error) {
    const json::Value* options = object.isObject() ? object.find("options") : nullptr;
    const json::Value* placement = object.isObject() ? object.find("placement") : nullptr;
    if (options == nullptr || placement == nullptr || !placement->isObject()) {
        error = "\"stencil\" must hold \"options\" and \"placement\" objects";
        return false;
    }
    if (!readStencilOptions(*options, stencil.options, error)) {
        error = "stencil options: " + error;
        return false;
    }
    const json::Value* centre = placement->find("centre");
    double xy[2] = {};
    if (centre == nullptr || !readRow(*centre, 2, xy) ||
        !readFloat(*placement, "angle", stencil.placement.angle, error) ||
        !readFloat(*placement, "scale", stencil.placement.scale, error) ||
        !(stencil.placement.scale >= StencilPlacement::kMinScale &&
          stencil.placement.scale <= StencilPlacement::kMaxScale)) {
        error = "stencil placement: \"centre\" [x, y], \"angle\" and \"scale\" (in range) are needed";
        return false;
    }
    stencil.placement.centre = Vec2{static_cast<float>(xy[0]), static_cast<float>(xy[1])};
    return true;
}

json::Value stencilJson(const StrokeStencil& stencil) {
    const StencilPlacement& p = stencil.placement;
    return json::Object{{"options", toJson(stencil.options)},
                        {"placement", json::Object{{"centre", json::Array{shortestDecimal(p.centre.x),
                                                                          shortestDecimal(p.centre.y)}},
                                                   {"angle", shortestDecimal(p.angle)},
                                                   {"scale", shortestDecimal(p.scale)}}}};
}

bool readCamera(const json::Value& object, Camera& camera, std::string& error) {
    if (!object.isObject()) {
        error = "\"camera\" must be an object";
        return false;
    }
    if (!readVec3(object, "focus", camera.focus, error) ||
        !readFloat(object, "distance", camera.distance, error) ||
        !readFloat(object, "yaw", camera.yaw, error) || !readFloat(object, "pitch", camera.pitch, error) ||
        !readFloat(object, "fieldOfViewY", camera.fieldOfViewY, error) ||
        !readFloat(object, "nearClip", camera.nearClip, error) ||
        !readFloat(object, "farClip", camera.farClip, error)) {
        error = "camera: " + error;
        return false;
    }
    camera.pivot = camera.focus;
    const json::Value* ortho = object.find("orthographic");
    if (ortho == nullptr || !ortho->isBool()) {
        error = "camera: \"orthographic\" must be true or false";
        return false;
    }
    camera.projection = ortho->asBool() ? ProjectionMode::Orthographic : ProjectionMode::Perspective;
    if (!(camera.distance > 0.0f)) {
        error = "camera: \"distance\" must be positive";
        return false;
    }
    return true;
}

} // namespace

std::optional<BrushKind> brushKindFromId(std::string_view id) {
    for (std::size_t k = 0; k < kBrushKindCount; ++k) {
        const auto kind = static_cast<BrushKind>(k);
        if (brushId(kind) == id) {
            return kind;
        }
    }
    return std::nullopt;
}

std::optional<StrokeFixture> parseStrokeFixture(std::string_view text, std::string& error) {
    const std::optional<json::Value> document = json::parse(text, error);
    if (!document) {
        return std::nullopt;
    }
    const json::Value* format = document->find("format");
    const json::Value* version = document->find("version");
    if (format == nullptr || !format->isString() || !json::isFormatName(format->asString(), kFormat)) {
        error = "not a stroke fixture (\"format\" must be \"cumadh-stroke-fixture\")";
        return std::nullopt;
    }
    if (version == nullptr || !version->isNumber() || version->asNumber() != kVersion) {
        error = "unsupported stroke fixture version";
        return std::nullopt;
    }

    StrokeFixture fixture;
    const json::Value* mesh = document->find("mesh");
    if (mesh == nullptr || !mesh->isString()) {
        error = "\"mesh\" must be a string";
        return std::nullopt;
    }
    fixture.meshPath = mesh->asString();
    double level = 0.0;
    if (!readNumber(*document, "level", level, error) || level < 0 || level > 12 ||
        level != std::floor(level)) {
        error = "\"level\" must be a whole number from 0 to 12";
        return std::nullopt;
    }
    fixture.level = static_cast<uint32_t>(level);
    if (const json::Value* after = document->find("after")) {
        if (!after->isString()) {
            error = "\"after\" must be a file name";
            return std::nullopt;
        }
        fixture.after = after->asString();
    }
    const json::Value* camera = document->find("camera");
    if (camera == nullptr || !readCamera(*camera, fixture.camera, error)) {
        if (camera == nullptr) {
            error = "\"camera\" is missing";
        }
        return std::nullopt;
    }
    double viewport[2] = {};
    const json::Value* viewportValue = document->find("viewport");
    if (viewportValue == nullptr || !readRow(*viewportValue, 2, viewport) || viewport[0] < 1 ||
        viewport[1] < 1) {
        error = "\"viewport\" must be [width, height] in pixels";
        return std::nullopt;
    }
    fixture.viewport = Vec2{static_cast<float>(viewport[0]), static_cast<float>(viewport[1])};

    const json::Value* brush = document->find("brush");
    const std::optional<BrushKind> kind =
        brush != nullptr && brush->isString() ? brushKindFromId(brush->asString()) : std::nullopt;
    if (!kind) {
        error = "\"brush\" must name a brush (sculpt, smooth or grab)";
        return std::nullopt;
    }
    fixture.settings.brush = *kind;
    const json::Value* invert = document->find("invert");
    if (invert == nullptr || !invert->isBool()) {
        error = "\"invert\" must be true or false";
        return std::nullopt;
    }
    fixture.settings.invert = invert->asBool();
    if (const json::Value* symmetry = document->find("symmetry")) {
        const std::optional<SymmetryAxis> axis =
            symmetry->isString() ? symmetryAxisFromId(symmetry->asString()) : std::nullopt;
        if (!axis) {
            error = "\"symmetry\" must be \"x\", \"y\" or \"z\" (a world mirror axis)";
            return std::nullopt;
        }
        fixture.settings.symmetry.mode = SymmetryMode::World;
        fixture.settings.symmetry.plane = MirrorPlane{Vec3{}, *axis};
    }
    if (const json::Value* stencil = document->find("stencil")) {
        if (!readStencil(*stencil, fixture.settings.stencil, error)) {
            return std::nullopt;
        }
    }
    const json::Value* preset = document->find("preset");
    if (preset == nullptr) {
        error = "\"preset\" is missing";
        return std::nullopt;
    }
    std::optional<BrushPreset> parsed = brushPresetFromJson(*preset, error);
    if (!parsed) {
        error = "preset: " + error;
        return std::nullopt;
    }
    fixture.settings.preset = std::move(*parsed);

    const json::Value* samples = document->find("samples");
    if (samples == nullptr || !samples->isArray()) {
        error = "\"samples\" must be an array";
        return std::nullopt;
    }
    for (const json::Value& row : samples->asArray()) {
        double v[4] = {};
        if (!readRow(row, 4, v)) {
            error = "each sample must be [time, x, y, pressure]";
            return std::nullopt;
        }
        input::PointerSample sample;
        sample.timeSeconds = v[0];
        sample.position = Vec2{static_cast<float>(v[1]), static_cast<float>(v[2])};
        sample.pressure = static_cast<float>(v[3]);
        sample.kind = input::PointerKind::Pen;
        sample.device = input::PointerDevice::Stylus;
        sample.phase = input::PointerPhase::Move;
        sample.buttons = 1;
        fixture.samples.push_back(input::normalized(sample));
    }
    const json::Value* moved = document->find("moved");
    if (moved != nullptr) {
        if (!moved->isArray()) {
            error = "\"moved\" must be an array";
            return std::nullopt;
        }
        for (const json::Value& row : moved->asArray()) {
            double v[4] = {};
            if (!readRow(row, 4, v) || v[0] < 0 || v[0] != std::floor(v[0])) {
                error = "each moved vertex must be [vertex, x, y, z]";
                return std::nullopt;
            }
            fixture.moved.push_back(
                {static_cast<uint32_t>(v[0]),
                 Vec3{static_cast<float>(v[1]), static_cast<float>(v[2]), static_cast<float>(v[3])}});
        }
    }
    return fixture;
}

std::string writeStrokeFixture(const StrokeFixture& fixture) {
    const Camera& c = fixture.camera;
    const json::Value camera = json::Object{{"focus", vec3Json(c.focus)},
                                            {"distance", shortestDecimal(c.distance)},
                                            {"yaw", shortestDecimal(c.yaw)},
                                            {"pitch", shortestDecimal(c.pitch)},
                                            {"fieldOfViewY", shortestDecimal(c.fieldOfViewY)},
                                            {"nearClip", shortestDecimal(c.nearClip)},
                                            {"farClip", shortestDecimal(c.farClip)},
                                            {"orthographic", c.projection == ProjectionMode::Orthographic}};
    // The header through json::write (indented), then the rows one per line.
    json::Object header{
        {"format", std::string(kFormat)},
        {"version", kVersion},
        {"note", "Regenerated only by tools/regen_golden.py brushes; review the diff before committing."},
        {"mesh", fixture.meshPath},
        {"level", static_cast<double>(fixture.level)},
        {"after", fixture.after},
        {"camera", camera},
        {"viewport", json::Array{shortestDecimal(fixture.viewport.x), shortestDecimal(fixture.viewport.y)}},
        {"brush", std::string(brushId(fixture.settings.brush))},
        {"invert", fixture.settings.invert},
        {"preset", toJson(fixture.settings.preset)}};
    if (fixture.settings.symmetry.mode == SymmetryMode::World) { // the only mode a fixture stores
        header.emplace_back("symmetry", std::string(symmetryAxisId(fixture.settings.symmetry.plane.axis)));
    }
    if (fixture.settings.stencil.options.enabled) {
        header.emplace_back("stencil", stencilJson(fixture.settings.stencil));
    }
    std::string text = json::write(json::Value(std::move(header)));
    // Reopen the object: drop the closing "}\n" and append the arrays.
    text.resize(text.rfind('}'));
    while (!text.empty() && (text.back() == '\n' || text.back() == ' ')) {
        text.pop_back();
    }
    text += ",\n  \"samples\": [\n";
    for (std::size_t i = 0; i < fixture.samples.size(); ++i) {
        const input::PointerSample& s = fixture.samples[i];
        text += "    [" + doubleText(s.timeSeconds) + ", " + floatText(s.position.x) + ", " +
                floatText(s.position.y) + ", " + floatText(s.pressure) + "]" +
                (i + 1 < fixture.samples.size() ? ",\n" : "\n");
    }
    text += "  ],\n  \"moved\": [\n";
    for (std::size_t i = 0; i < fixture.moved.size(); ++i) {
        const MovedVertex& m = fixture.moved[i];
        text += "    [" + std::to_string(m.vertex) + ", " + floatText(m.position.x) + ", " +
                floatText(m.position.y) + ", " + floatText(m.position.z) + "]" +
                (i + 1 < fixture.moved.size() ? ",\n" : "\n");
    }
    text += "  ]\n}\n";
    return text;
}

std::unique_ptr<StrokeDelta> replayStroke(MultiresMesh& mesh, const StrokeFixture& fixture) {
    StrokeEngine engine(mesh, fixture.settings, fixture.camera);
    if (!engine.begin()) {
        return nullptr;
    }
    for (const input::PointerSample& sample : fixture.samples) {
        engine.add(sample, fixture.viewport);
    }
    return engine.finish(fixture.settings.preset.name);
}

bool resolveFixtureAlphas(StrokeFixture& fixture, const AlphaResolver& resolve, std::string& error) {
    StrokeSettings& settings = fixture.settings;
    if (settings.preset.stamp.enabled) {
        settings.stampImage = resolve(AlphaKind::Stamp, settings.preset.stamp.image);
        if (settings.stampImage == nullptr) {
            error = "no stamp called \"" + settings.preset.stamp.image + "\"";
            return false;
        }
    }
    if (settings.stencil.options.enabled) {
        settings.stencil.image = resolve(AlphaKind::Stencil, settings.stencil.options.image);
        if (settings.stencil.image == nullptr) {
            error = "no stencil called \"" + settings.stencil.options.image + "\"";
            return false;
        }
    }
    return true;
}

std::vector<MovedVertex> movedVertices(std::span<const Vec3> before, std::span<const Vec3> after) {
    std::vector<MovedVertex> moved;
    for (std::size_t v = 0; v < before.size() && v < after.size(); ++v) {
        const Vec3 a = before[v];
        const Vec3 b = after[v];
        if (std::bit_cast<std::array<uint32_t, 3>>(a) != std::bit_cast<std::array<uint32_t, 3>>(b)) {
            moved.push_back({static_cast<uint32_t>(v), b});
        }
    }
    return moved;
}

} // namespace cumadh::sculpt
