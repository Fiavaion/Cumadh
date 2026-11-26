// Displacement Map -> Sculpt Layer (src/bake/displacement_layer.h, ADR-031; MUDBOX_PARITY
// §6 "import applies a scalar/vector map back to a level as a new layer"): Cumadh's own maps
// re-imported onto the same base give back the surface they were extracted from, the
// midpoint, scale, seam and UDIM rules on analytic cases, the refusals, and the command's
// bit-exact undo and redo.

#include "bake/bake_maps.h"
#include "bake/displacement_layer.h"
#include "bake_test_meshes.h"
#include "core/undo/undo_stack.h"
#include "core/undo/undo_test_support.h"
#include "vdm_reference.h"

#include "core/mesh/primitives.h"
#include "core/multires/multires_mesh.h"

#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

using namespace cumadh;
using namespace cumadh::bake;

namespace {

constexpr uint32_t kLevels = 3;

MultiresMesh withLevels(const Mesh& base, uint32_t levels) {
    MultiresMesh mesh(base);
    for (uint32_t l = 0; l < levels; ++l) {
        REQUIRE(mesh.addLevel().status == AddLevelStatus::Added);
    }
    return mesh;
}

// uvQuadSphere(3) to kLevels with detail only along the level's normals (a scalar map can
// carry all of it).
MultiresMesh normalDetailAsset() {
    MultiresMesh mesh = withLevels(testing::uvQuadSphere(3), kLevels);
    const MultiresLevel& top = mesh.levelData(kLevels);
    std::vector<uint32_t> vertices(top.smoothed.size());
    std::vector<Vec3> positions(top.smoothed.size());
    for (uint32_t v = 0; v < vertices.size(); ++v) {
        const Vec3 p = top.smoothed[v];
        const float h =
            0.06f * std::sin(5.0f * p.x + 1.0f) * std::cos(4.0f * p.y) + 0.03f * std::sin(7.0f * p.z);
        vertices[v] = v;
        positions[v] = p + top.frames[v].normal * h;
    }
    REQUIRE(mesh.setPositions(kLevels, vertices, positions));
    return mesh;
}

BakedMap extract(const MultiresMesh& mesh, MapRequest request, uint32_t size) {
    BakeInput input;
    BakeSettings settings;
    std::string error;
    REQUIRE(levelsInput(mesh, 0, kLevels, input, settings, error));
    settings.width = settings.height = size;
    settings.padding = 4;
    settings.maps = {request};
    BakeResult result = bakeMaps(input, settings);
    REQUIRE(result.ok);
    REQUIRE(result.method == Method::Subdivision);
    return std::move(result.maps[0]);
}

std::vector<DisplacementTile> tilesOf(const BakedMap& map) {
    std::vector<DisplacementTile> tiles;
    for (const BakedTile& tile : map.tiles) {
        tiles.push_back({tile.tile.number(), tile.image});
    }
    return tiles;
}

// Imports through the command on `stack`; returns the computation's result.
DisplacementLayerResult importInto(MultiresMesh& mesh, UndoStack& stack,
                                   std::span<const DisplacementTile> tiles,
                                   const DisplacementLayerSettings& settings) {
    DisplacementLayerResult result = displacementLayer(mesh, tiles, settings);
    if (result.ok) {
        REQUIRE(stack.execute(std::make_unique<ImportLayerCommand>(mesh, settings.level, "Imported",
                                                                   std::move(result.offsets))));
    }
    return result;
}

// An image of constant `value` per channel.
Image constantImage(int size, std::vector<float> value) {
    std::string error;
    std::optional<Image> image =
        Image::create(size, size, static_cast<int>(value.size()), PixelType::Float32, error);
    REQUIRE(image);
    for (int y = 0; y < size; ++y) {
        for (int x = 0; x < size; ++x) {
            for (int c = 0; c < static_cast<int>(value.size()); ++c) {
                image->setSample(x, y, c, value[static_cast<std::size_t>(c)]);
            }
        }
    }
    return std::move(*image);
}

bool near(Vec3 a, Vec3 b, float tolerance = 1e-5f) { return length(a - b) <= tolerance; }

} // namespace

// The tolerance: PRD M4's bar for a renderer applying a Cumadh map is 0.5 % of the bounding-box
// diagonal (max). Cumadh applying its own map uses the same surface, frames and correspondence
// as the extraction, so what is left is the texel grid alone: bilinear reading of a map whose
// texels are means over their area, and padded texels at the island borders. On the
// validation asset at 1024 x 1024 that measures well under a tenth of the bar (logged
// below), so the bar here is 0.05 % max and 0.01 % RMS: ten times tighter than the PRD's
// (relative tangent space excepted, see below).
// Test names stay ASCII: ctest on Windows passes them to Catch2 through the ANSI code page,
// and "é" no longer matches (LESSON-TEST-041).
TEST_CASE("An extracted vector displacement map re-imported as a layer gives back the surface",
          "[bake][import][vdm]") {
    const MultiresMesh source = testing::vdmAsset(kLevels);
    const std::span<const Vec3> high = source.level(kLevels).positions;
    for (const VectorSpace space :
         {VectorSpace::AbsoluteTangent, VectorSpace::RelativeTangent, VectorSpace::Object}) {
        INFO("space " << static_cast<int>(space));
        MapRequest request;
        request.kind = MapKind::VectorDisplacement;
        request.vectorSpace = space;
        const std::vector<DisplacementTile> tiles = tilesOf(extract(source, request, 1024));

        MultiresMesh mesh = withLevels(testing::uvQuadSphere(3), kLevels);
        const testing::VdmError bare = testing::compareVertices(mesh.level(kLevels).positions, high);
        UndoStack stack;
        DisplacementLayerSettings settings;
        settings.space = space;
        settings.level = kLevels;
        const DisplacementLayerResult result = importInto(mesh, stack, tiles, settings);
        REQUIRE(result.ok);
        CHECK(result.verticesWithoutMap == 0);
        CHECK(result.nonFiniteSamples == 0);
        const testing::VdmError error = testing::compareVertices(mesh.level(kLevels).positions, high);
        WARN("space " << static_cast<int>(space) << ": max " << error.maxPercent() << " %, rms "
                      << error.rmsPercent() << " % of the diagonal (undisplaced max " << bare.maxPercent()
                      << " %)");
        // Relative tangent space's frame is the triangle's own (vector_displacement.h), so it
        // jumps across every edge: texels near an edge blend values written in two frames,
        // which no frame at the vertex decodes exactly. It is held to the PRD's bar.
        const bool relative = space == VectorSpace::RelativeTangent;
        CHECK(error.maxPercent() < (relative ? 0.5 : 0.05));
        CHECK(error.rmsPercent() < (relative ? 0.05 : 0.01));
        CHECK(bare.maxPercent() > 2.0); // the detail is far beyond the bar
        REQUIRE(mesh.layers(kLevels).layers.size() == 1);
        CHECK(mesh.layers(kLevels).layers[0].name == "Imported");
    }
}

TEST_CASE("An extracted displacement map re-imported as a layer gives back detail along the normal",
          "[bake][import][displacement]") {
    const MultiresMesh source = normalDetailAsset();
    const std::span<const Vec3> high = source.level(kLevels).positions;
    MapRequest raw;
    raw.kind = MapKind::Displacement;
    MapRequest normalised = raw;
    normalised.normalise = true;
    for (const MapRequest& request : {raw, normalised}) {
        INFO("normalised " << request.normalise);
        const BakedMap map = extract(source, request, 1024);
        MultiresMesh mesh = withLevels(testing::uvQuadSphere(3), kLevels);
        UndoStack stack;
        DisplacementLayerSettings settings;
        settings.kind = DisplacementKind::Scalar;
        settings.level = kLevels;
        settings.midpoint = map.midpoint; // as the extraction reports them
        settings.scale = 1.0f / map.scale;
        const DisplacementLayerResult result = importInto(mesh, stack, tilesOf(map), settings);
        REQUIRE(result.ok);
        const testing::VdmError error = testing::compareVertices(mesh.level(kLevels).positions, high);
        WARN("scalar, normalised " << request.normalise << ": max " << error.maxPercent() << " %, rms "
                                   << error.rmsPercent() << " %");
        CHECK(error.maxPercent() < 0.05);
        CHECK(error.rmsPercent() < 0.01);
    }
}

TEST_CASE("Midpoint and scale turn map values into offsets", "[bake][import]") {
    const Mesh plane = testing::uvPlane(4, 2.0f);
    SECTION("scalar: along the normal") {
        for (const auto& [midpoint, scale, expected] :
             {std::tuple{0.0f, 1.0f, 0.75f}, std::tuple{0.5f, 2.0f, 0.5f}, std::tuple{0.5f, -1.0f, -0.25f}}) {
            MultiresMesh mesh = withLevels(plane, 1);
            const std::vector<Vec3> before = mesh.level(1).positions;
            const std::vector<DisplacementTile> tiles{{kFirstUdim, constantImage(8, {0.75f})}};
            UndoStack stack;
            DisplacementLayerSettings settings;
            settings.kind = DisplacementKind::Scalar;
            settings.midpoint = midpoint;
            settings.scale = scale;
            REQUIRE(importInto(mesh, stack, tiles, settings).ok);
            for (uint32_t v = 0; v < before.size(); ++v) {
                INFO("vertex " << v);
                CHECK(near(mesh.level(1).positions[v], before[v] + Vec3{0, 0, expected}));
            }
        }
    }
    SECTION("vector: tangent, normal and bitangent from red, green and blue") {
        // UVs follow x and y, so tangent +X, bitangent +Y, normal +Z.
        MultiresMesh mesh = withLevels(plane, 1);
        const std::vector<Vec3> before = mesh.level(1).positions;
        const std::vector<DisplacementTile> tiles{{kFirstUdim, constantImage(8, {0.6f, 0.7f, 0.8f})}};
        UndoStack stack;
        DisplacementLayerSettings settings;
        settings.midpoint = 0.5f;
        settings.scale = 2.0f;
        REQUIRE(importInto(mesh, stack, tiles, settings).ok);
        for (uint32_t v = 0; v < before.size(); ++v) {
            INFO("vertex " << v);
            CHECK(near(mesh.level(1).positions[v], before[v] + Vec3{0.2f, 0.6f, 0.4f}));
        }
    }
}

TEST_CASE("Each corner reads its face's UDIM tile and tile borders average", "[bake][import][udim]") {
    // A unit plane whose UVs span two tiles: u = 2 x.
    Mesh base = testing::uvPlane(4, 1.0f);
    for (Vec2& uv : base.uvs) {
        uv.x *= 2.0f;
    }
    const std::vector<DisplacementTile> both{{kFirstUdim, constantImage(4, {0.0f, 0.0f, 1.0f})},
                                             {kFirstUdim + 1, constantImage(4, {0.0f, 0.0f, 3.0f})}};
    DisplacementLayerSettings settings;
    settings.space = VectorSpace::Object;

    MultiresMesh mesh = withLevels(base, 1);
    const std::vector<Vec3> before = mesh.level(1).positions;
    UndoStack stack;
    DisplacementLayerResult result = importInto(mesh, stack, both, settings);
    REQUIRE(result.ok);
    CHECK(result.verticesWithoutMap == 0);
    for (uint32_t v = 0; v < before.size(); ++v) {
        const float x = before[v].x;
        const float expected = x < 0.49f ? 1.0f : x > 0.51f ? 3.0f : 2.0f; // the border: the mean
        INFO("vertex " << v << " at x " << x);
        CHECK(near(mesh.level(1).positions[v], before[v] + Vec3{0, 0, expected}));
    }

    // Tile 1002 missing: its vertices stay, counted; the border takes 1001's value alone.
    MultiresMesh partial = withLevels(base, 1);
    UndoStack partialStack;
    result = importInto(partial, partialStack, std::span(both).first(1), settings);
    REQUIRE(result.ok);
    uint64_t right = 0;
    for (uint32_t v = 0; v < before.size(); ++v) {
        const float x = before[v].x;
        right += x > 0.51f ? 1 : 0;
        const float expected = x > 0.51f ? 0.0f : 1.0f;
        INFO("vertex " << v << " at x " << x);
        CHECK(near(partial.level(1).positions[v], before[v] + Vec3{0, 0, expected}));
    }
    CHECK(result.verticesWithoutMap == right);
}

TEST_CASE("A vertex on a UV seam takes the mean of its sides", "[bake][import][seam]") {
    // Two quads side by side; the left one's UVs in u 0-0.2, the right one's in u 0.8-1, so
    // the middle column of vertices has two UVs. A 2 x 1 map reads its left texel exactly
    // left of u = 0.25 and its right texel exactly right of u = 0.75.
    Mesh base;
    base.positions = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {0, 1, 0}, {1, 1, 0}, {2, 1, 0}};
    base.addFace({0, 1, 4, 3});
    base.addFace({1, 2, 5, 4});
    base.uvs = {{0.0f, 0.0f}, {0.2f, 0.0f}, {0.2f, 1.0f}, {0.0f, 1.0f},
                {0.8f, 0.0f}, {1.0f, 0.0f}, {1.0f, 1.0f}, {0.8f, 1.0f}};
    std::string error;
    std::optional<Image> image = Image::create(2, 1, 3, PixelType::Float32, error);
    REQUIRE(image);
    image->setSample(0, 0, 0, 1.0f); // left: +X
    image->setSample(1, 0, 1, 1.0f); // right: +Y
    const std::vector<DisplacementTile> tiles{{kFirstUdim, std::move(*image)}};

    MultiresMesh mesh = withLevels(base, 1);
    const std::vector<Vec3> before = mesh.level(1).positions;
    UndoStack stack;
    DisplacementLayerSettings settings;
    settings.space = VectorSpace::Object;
    REQUIRE(importInto(mesh, stack, tiles, settings).ok);
    for (uint32_t v = 0; v < before.size(); ++v) {
        const float x = before[v].x;
        const Vec3 expected = x < 0.99f ? Vec3{1, 0, 0} : x > 1.01f ? Vec3{0, 1, 0} : Vec3{0.5f, 0.5f, 0};
        INFO("vertex " << v << " at x " << x);
        CHECK(near(mesh.level(1).positions[v], before[v] + expected));
    }
}

TEST_CASE("Importing a map refuses what it cannot place", "[bake][import]") {
    const std::vector<DisplacementTile> grey{{kFirstUdim, constantImage(4, {0.5f})}};
    const std::vector<DisplacementTile> rgb{{kFirstUdim, constantImage(4, {0.1f, 0.2f, 0.3f})}};
    DisplacementLayerSettings settings;

    // No UVs: a clear reason, nothing computed.
    MultiresMesh noUvs = withLevels(makeQuadSphere(2), 1);
    DisplacementLayerResult result = displacementLayer(noUvs, rgb, settings);
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("no UVs") != std::string::npos);

    MultiresMesh mesh = withLevels(testing::uvQuadSphere(2), 2);
    settings.level = 0; // layers live above the base
    CHECK_FALSE(displacementLayer(mesh, rgb, settings).ok);
    settings.level = 3; // no such level
    CHECK_FALSE(displacementLayer(mesh, rgb, settings).ok);
    settings.level = 1;
    settings.baseLevel = 1; // the map's level must be below
    CHECK_FALSE(displacementLayer(mesh, rgb, settings).ok);
    settings.baseLevel = 0;
    CHECK(displacementLayer(mesh, rgb, settings).ok);

    // A vector map needs three channels; a scalar one reads the first of any.
    result = displacementLayer(mesh, grey, settings);
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("three") != std::string::npos);
    settings.kind = DisplacementKind::Scalar;
    CHECK(displacementLayer(mesh, grey, settings).ok);
    CHECK(displacementLayer(mesh, rgb, settings).ok);

    // No images, a tile twice, a tile number out of range.
    CHECK_FALSE(displacementLayer(mesh, std::span<const DisplacementTile>{}, settings).ok);
    const std::vector<DisplacementTile> twice{grey[0], grey[0]};
    CHECK_FALSE(displacementLayer(mesh, twice, settings).ok);
    const std::vector<DisplacementTile> outOfRange{{42, constantImage(4, {0.5f})}};
    CHECK_FALSE(displacementLayer(mesh, outOfRange, settings).ok);

    // A level waiting to be re-smoothed after an edit below it.
    const std::vector<uint32_t> moved{0};
    const std::vector<Vec3> to{mesh.level(1).positions[0] + Vec3{0, 0, 0.1f}};
    REQUIRE(mesh.setActiveLevel(1));
    REQUIRE(mesh.setPositions(1, moved, to));
    settings.level = 2;
    result = displacementLayer(mesh, grey, settings);
    CHECK_FALSE(result.ok);
    CHECK(result.error.find("waits") != std::string::npos);
}

TEST_CASE("Non-finite map samples read as zero and are counted", "[bake][import]") {
    Image image = constantImage(4, {0.25f});
    image.setSample(0, 0, 0, std::numeric_limits<float>::quiet_NaN());
    image.setSample(3, 3, 0, std::numeric_limits<float>::infinity());
    const std::vector<DisplacementTile> tiles{{kFirstUdim, std::move(image)}};
    MultiresMesh mesh = withLevels(testing::uvPlane(4, 2.0f), 1);
    DisplacementLayerSettings settings;
    settings.kind = DisplacementKind::Scalar;
    const DisplacementLayerResult result = displacementLayer(mesh, tiles, settings);
    REQUIRE(result.ok);
    CHECK(result.nonFiniteSamples > 0);
    CHECK(std::isfinite(result.largestOffset));
    CHECK(result.largestOffset <= 0.25f + 1e-6f);
}

TEST_CASE("The import is one command undone and redone bit for bit", "[bake][import][undo]") {
    const MultiresMesh source = testing::vdmAsset(2);
    BakeInput input;
    BakeSettings bake;
    std::string error;
    REQUIRE(levelsInput(source, 0, 2, input, bake, error));
    bake.width = bake.height = 128;
    MapRequest request;
    bake.maps = {request};
    const BakeResult baked = bakeMaps(input, bake);
    REQUIRE(baked.ok);

    MultiresMesh mesh = withLevels(testing::uvQuadSphere(3), 2);
    UndoStack stack;
    // An existing layer below, so ids and order matter.
    REQUIRE(stack.execute(std::make_unique<AddLayerCommand>(mesh, 2, "First")));
    const MultiresMesh before = mesh;
    DisplacementLayerSettings settings;
    settings.level = 2;
    const DisplacementLayerResult result = displacementLayer(mesh, tilesOf(baked.maps[0]), settings);
    REQUIRE(result.ok);
    REQUIRE(result.movedVertices > 0);
    auto command = std::make_unique<ImportLayerCommand>(mesh, 2, "Imported", result.offsets);
    ImportLayerCommand* import = command.get();
    REQUIRE(stack.execute(std::move(command)));
    CHECK(import->id() == 2);
    CHECK(mesh.layers(2).layers.back().id == 2);
    const MultiresMesh after = mesh;
    CHECK_FALSE(undo_test::sameBits(before.level(2).positions, after.level(2).positions));

    for (int round = 0; round < 2; ++round) {
        REQUIRE(stack.undo());
        undo_test::requireSameRaw(mesh, before);
        REQUIRE(stack.redo());
        undo_test::requireSameRaw(mesh, after);
    }
    // Offsets made for another level's vertex count are refused.
    CHECK_FALSE(stack.execute(std::make_unique<ImportLayerCommand>(mesh, 1, "Wrong", result.offsets)));
}

TEST_CASE("The import reports progress and can be cancelled", "[bake][import][job]") {
    MultiresMesh mesh = withLevels(testing::uvQuadSphere(3), 3);
    const std::vector<DisplacementTile> tiles{{kFirstUdim, constantImage(16, {0.01f, 0.02f, 0.03f})}};
    DisplacementLayerSettings settings;
    settings.level = 3;
    std::vector<double> reported;
    BakeControl control;
    control.progress = [&reported](double fraction) { reported.push_back(fraction); };
    const DisplacementLayerResult result = displacementLayer(mesh, tiles, settings, control);
    REQUIRE(result.ok);
    REQUIRE_FALSE(reported.empty());
    CHECK(reported.back() == 1.0);
    for (std::size_t i = 1; i < reported.size(); ++i) {
        CHECK(reported[i] >= reported[i - 1]);
    }
    const std::atomic<bool> stop = true;
    control.cancel = &stop;
    const DisplacementLayerResult cancelled = displacementLayer(mesh, tiles, settings, control);
    CHECK_FALSE(cancelled.ok);
    CHECK(cancelled.cancelled);
}
