// Hostile and oversized .cumadh files (io/project, ADR-020; M4 review B1, F1, F2): nothing is
// allocated from a size the archive alone claims, levels are estimated from the manifest
// against the memory budget before any is built, paint images are checked against their
// channel before decoding, and the checks the review's surviving mutants removed each
// have a file that needs them.

#include "core/json/json.h"
#include "core/mesh/mesh.h"
#include "io/image/image_io.h"
#include "io/project/project.h"
#include "io/project/project_blobs.h"
#include "io/project/zip_archive.h"
#include "io/project_file_support.h"
#include "io/project_test_support.h"
#include "io/temp_file.h"

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <string>
#include <vector>

namespace cumadh {

using namespace project_test;
using test::TempFile;

namespace {

// Made by a script (session scratchpad fixtures.py): a zip whose manifest.json holds
// `{"format":"cumadh-project","version":1,"objects":[]}` and four spaces, recorded (size and
// CRC-32, in both headers) as the text without the spaces.
const std::vector<uint8_t> kLongerThanRecorded = {
    0x50, 0x4b, 0x03, 0x04, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x0a, 0x5b, 0x43, 0x5d, 0xc0, 0xb6,
    0xdf, 0x12, 0x33, 0x00, 0x00, 0x00, 0x31, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x00, 0x00, 0x6d, 0x61,
    0x6e, 0x69, 0x66, 0x65, 0x73, 0x74, 0x2e, 0x6a, 0x73, 0x6f, 0x6e, 0xab, 0x56, 0x4a, 0xcb, 0x2f,
    0xca, 0x4d, 0x2c, 0x51, 0xb2, 0x52, 0x4a, 0x2e, 0x4a, 0xd5, 0x2d, 0x28, 0xca, 0xcf, 0x4a, 0x4d,
    0x2e, 0x51, 0xd2, 0x51, 0x2a, 0x4b, 0x2d, 0x2a, 0xce, 0xcc, 0xcf, 0x53, 0xb2, 0x32, 0xd4, 0x51,
    0xca, 0x4f, 0x02, 0x09, 0x16, 0x2b, 0x59, 0x45, 0xc7, 0xd6, 0x2a, 0x00, 0x01, 0x00, 0x50, 0x4b,
    0x01, 0x02, 0x14, 0x00, 0x14, 0x00, 0x00, 0x00, 0x08, 0x00, 0x0a, 0x5b, 0x43, 0x5d, 0xc0, 0xb6,
    0xdf, 0x12, 0x33, 0x00, 0x00, 0x00, 0x31, 0x00, 0x00, 0x00, 0x0d, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x01, 0x00, 0x00, 0x00, 0x00, 0x6d, 0x61, 0x6e, 0x69,
    0x66, 0x65, 0x73, 0x74, 0x2e, 0x6a, 0x73, 0x6f, 0x6e, 0x50, 0x4b, 0x05, 0x06, 0x00, 0x00, 0x00,
    0x00, 0x01, 0x00, 0x01, 0x00, 0x3b, 0x00, 0x00, 0x00, 0x5e, 0x00, 0x00, 0x00, 0x00, 0x00,
};

// The review's PNG bomb: a valid header claiming 16384 x 16384 RGBA8 (1 GiB) and no data.
const std::vector<uint8_t> kPngBomb = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48,
    0x44, 0x52, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x40, 0x00, 0x08, 0x06, 0x00, 0x00,
    0x00, 0xa9, 0xc8, 0x10, 0x84, 0x00, 0x00, 0x00, 0x0c, 0x49, 0x44, 0x41, 0x54, 0x78,
    0x9c, 0x63, 0x60, 0xa0, 0x0c, 0x00, 0x00, 0x00, 0x40, 0x00, 0x01, 0xb7, 0x34, 0x7c,
    0xef, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

Mesh unitQuad() {
    Mesh quad;
    quad.positions = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}};
    quad.faces = {{0, 4}};
    quad.corners = {0, 1, 2, 3};
    return quad;
}

// The review's probe shape: one quad and `levels` levels listed with their true vertex
// counts and zero detail, named but (for the refusals) never needed. 2 kB on disk.
void writeQuadProject(const std::filesystem::path& path, std::size_t levels, std::size_t active) {
    io::ZipWriter zip;
    REQUIRE(zip.open(path).empty());
    REQUIRE(zip.add("objects/0/base.bin", io::encodeMeshBlob(unitQuad()), io::ZipMethod::Store).empty());
    json::Array list;
    uint64_t vertices = 4;
    uint64_t edges = 4;
    uint64_t faces = 1;
    uint64_t corners = 4;
    for (std::size_t k = 1; k <= levels; ++k) {
        const uint64_t next = vertices + edges + faces;
        edges = 2 * edges + corners;
        faces = corners;
        corners *= 4;
        vertices = next;
        list.emplace_back(json::Object{{"level", static_cast<double>(k)},
                                       {"vertices", static_cast<double>(vertices)},
                                       {"detail", "objects/0/level" + std::to_string(k) + "/detail.f32"},
                                       {"nextLayerId", 1},
                                       {"layers", json::Array{}}});
    }
    const json::Object object{{"name", "q"},
                              {"visible", true},
                              {"activeLevel", static_cast<double>(active)},
                              {"base", "objects/0/base.bin"},
                              {"levels", std::move(list)}};
    const json::Object manifest{
        {"format", "cumadh-project"}, {"version", 1}, {"objects", json::Array{object}}};
    const std::string text = json::write(manifest);
    REQUIRE(zip.add("manifest.json", bytesOf(text), io::ZipMethod::Deflate).empty());
    REQUIRE(zip.close().empty());
}

io::ProjectControl withBudget(uint64_t cpuBytes, uint64_t gpuBytes = 0) {
    io::ProjectControl control;
    control.budget = MemoryBudget{cpuBytes, gpuBytes};
    return control;
}

constexpr uint64_t kMiB = uint64_t{1} << 20;

} // namespace

TEST_CASE("A project listing more levels than the budget allows is refused before any is built",
          "[io][project][limits]") {
    TempFile file("cumadh_project_levels", ".cumadh");
    // Level 13 of one quad: 4^13 = 67 M faces, about 12 GB to rebuild (the review's probe).
    writeQuadProject(file.path(), 13, 13);
    const auto started = std::chrono::steady_clock::now();
    const io::ProjectReadResult result = io::loadProject(file.path(), withBudget(1024 * kMiB));
    const auto took = std::chrono::steady_clock::now() - started;
    INFO(result.error);
    REQUIRE_FALSE(result.ok());
    // Refused from the manifest's counts: no level was built, so none of the detail entries
    // (absent from the file) was asked for, and it took no time.
    CHECK(result.error.find("of memory to open") != std::string::npos);
    CHECK(result.error.find("1.0 GB") != std::string::npos);
    CHECK(result.error.find("level ") != std::string::npos);
    CHECK(result.error.find("detail.f32") == std::string::npos);
    CHECK(took < std::chrono::seconds(2));
}

TEST_CASE("A level the budget allows is still built and a level beyond it is refused by name",
          "[io][project][limits]") {
    TempFile file("cumadh_project_levels_fit", ".cumadh");
    // Three levels of one quad fit any budget; the build then asks for level 1's detail,
    // which this file does not have: the refusal comes from reading, not from the budget.
    writeQuadProject(file.path(), 3, 3);
    const io::ProjectReadResult small = io::loadProject(file.path(), withBudget(64 * kMiB));
    REQUIRE_FALSE(small.ok());
    CHECK(small.error.find("level1/detail.f32") != std::string::npos);

    // Level 11 needs about 0.8 GB at its peak: refused under 256 MB, naming level 10 or 11.
    writeQuadProject(file.path(), 11, 11);
    const io::ProjectReadResult large = io::loadProject(file.path(), withBudget(256 * kMiB));
    INFO(large.error);
    REQUIRE_FALSE(large.ok());
    CHECK(large.error.find("of memory to open (level 1") != std::string::npos);
}

TEST_CASE("The shown level's GPU memory is checked against the GPU budget", "[io][project][limits]") {
    TempFile file("cumadh_project_gpu", ".cumadh");
    writeQuadProject(file.path(), 9, 9); // 262 k faces: about 10 MB of GPU buffers
    const io::ProjectReadResult result = io::loadProject(file.path(), withBudget(0, kMiB));
    INFO(result.error);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error.find("of GPU memory") != std::string::npos);
    CHECK(result.error.find("level 9") != std::string::npos);
}

TEST_CASE("A level past 32-bit vertex indices is refused without a budget", "[io][project][limits]") {
    TempFile file("cumadh_project_huge", ".cumadh");
    writeQuadProject(file.path(), 17, 0); // level 17 of a quad: 17 billion vertices
    const io::ProjectReadResult result = io::loadProject(file.path());
    INFO(result.error);
    REQUIRE_FALSE(result.ok());
    CHECK(result.error.find("more vertices than Cumadh can index") != std::string::npos);
}

TEST_CASE("An entry recorded larger than its contents call for is refused before it is read",
          "[io][project][limits]") {
    TempFile file("cumadh_project_bomb", ".cumadh");
    {
        // A valid MESH head for one quad, then 64 MB of zeros: the archive says 64 MB, the
        // blob's own counts say 104 bytes. (The review's bomb: 1 GiB in 1 MB.)
        std::vector<uint8_t> blob = io::encodeMeshBlob(unitQuad());
        blob.resize(blob.size() + 64 * kMiB, 0);
        io::ZipWriter zip;
        REQUIRE(zip.open(file.path()).empty());
        REQUIRE(zip.add("objects/0/base.bin", blob, io::ZipMethod::Deflate).empty());
        const std::string manifest =
            R"({"format":"cumadh-project","version":1,"objects":[{"name":"q",)"
            R"("visible":true,"activeLevel":0,"base":"objects/0/base.bin","levels":[]}]})";
        REQUIRE(zip.add("manifest.json", bytesOf(manifest), io::ZipMethod::Deflate).empty());
        REQUIRE(zip.close().empty());
    }
    CHECK(std::filesystem::file_size(file.path()) < kMiB);
    requireRefused(file.path(), "where its contents call for 104");
}

TEST_CASE("Data past an entry's recorded size is refused", "[io][project][limits]") {
    TempFile file("cumadh_project_trailing", ".cumadh");
    writeBytes(file.path(), kLongerThanRecorded);
    // The first 49 bytes alone are a valid empty project, with a matching CRC-32.
    requireRefused(file.path(), "cannot read manifest.json");
}

TEST_CASE("An entry larger than its kind may hold is refused by size", "[io][project][limits]") {
    Saved saved;
    TempFile bad("cumadh_project_big_image", ".cumadh");
    // A 512 x 512 RGBA8 channel: its images may be at most about 1.1 MB plus 1 MB. A valid
    // image followed by 3 MB more is refused by its size, not decoded.
    std::string error;
    const Image image = *Image::create(512, 512, 4, PixelType::UInt8, error);
    std::vector<uint8_t> png;
    REQUIRE(io::encodeImage("x.png", image, png).empty());
    png.resize(png.size() + 3 * kMiB, 0);
    rewrite(saved.file.path(), bad.path(), {{"objects/0/paint/diffuse/layer1.1001.png", png}});
    requireRefused(bad.path(), "more than such an entry can hold");

    // The same rule in the reader itself.
    io::ZipReader reader;
    REQUIRE(reader.open(bad.path()).empty());
    CHECK_FALSE(reader.read("objects/0/paint/diffuse/layer1.1001.png", 3 * kMiB, error));
    CHECK(error.find("more than such an entry can hold") != std::string::npos);
}

TEST_CASE("A paint image whose header claims another size is refused before it is decoded",
          "[io][project][limits]") {
    const io::ImageReadResult bomb = io::decodeImage("layer.png", kPngBomb, io::ImageExtent{512, 512});
    REQUIRE_FALSE(bomb.ok());
    CHECK(bomb.error.find("16384 x 16384 pixels where 512 x 512") != std::string::npos);

    Saved saved;
    TempFile bad("cumadh_project_png_bomb", ".cumadh");
    rewrite(saved.file.path(), bad.path(), {{"objects/0/paint/diffuse/layer1.1001.png", kPngBomb}});
    requireRefused(bad.path(), "16384 x 16384 pixels");
}

TEST_CASE("Every paint layer read stays in the account of the open", "[io][project][limits]") {
    // Twelve 512 x 512 RGBA8 layers (1 MB each decoded) on one quad: each fits a 6 MB budget
    // alone, all of them do not.
    Scene scene;
    scene.objects.push_back(SceneObject{"q", MultiresMesh(unitQuad()), true});
    auto document = std::make_unique<paint::PaintDocument>();
    paint::ChannelStack* stack = document->addChannel(paint::PaintChannel::Diffuse, 512);
    REQUIRE(stack != nullptr);
    for (int i = 0; i < 12; ++i) {
        const uint32_t layer = stack->addLayer("layer " + std::to_string(i));
        stack->layer(layer)
            ->texels.obtain(paint::TileKey{1001, static_cast<uint32_t>(i)})
            .store(0, {1, 0, 0, 1});
    }
    stack->recompositeAll();
    TempFile file("cumadh_project_paint_account", ".cumadh");
    io::ProjectSave save{&scene, {}, {document.get()}};
    REQUIRE(io::saveProject(file.path(), save).ok());
    requireRefused(file.path(), "of memory to open (objects/0/paint", withBudget(6 * kMiB));
    REQUIRE(io::loadProject(file.path(), withBudget(64 * kMiB)).ok());
}

TEST_CASE("Paint layers count against the budget of the open", "[io][project][limits]") {
    Saved saved;
    // The test project's paint alone needs more than 4 MB (several 512 x 512 layers).
    requireRefused(saved.file.path(), "of memory to open (objects/0/paint", withBudget(4 * kMiB));
    REQUIRE(io::loadProject(saved.file.path(), withBudget(4096 * kMiB)).ok());
}

TEST_CASE("Manifest checks the review's mutants removed each refuse a file", "[io][project][limits]") {
    Saved saved;
    TempFile bad("cumadh_project_mutants", ".cumadh");
    std::string error;

    SECTION("a layer id equal to the level's next id") {
        json::Value manifest = manifestOf(saved.file.path());
        json::Value& level = memberOf(memberOf(manifest, "objects").asArray()[0], "levels").asArray()[1];
        const double next = memberOf(level, "nextLayerId").asNumber();
        memberOf(memberOf(level, "layers").asArray()[0], "id") = json::Value(next);
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
        requireRefused(bad.path(), "id or opacity is out of range");
    }
    SECTION("levels listed out of order") {
        json::Value manifest = manifestOf(saved.file.path());
        json::Value& levels = memberOf(memberOf(manifest, "objects").asArray()[0], "levels");
        memberOf(levels.asArray()[0], "level") = json::Value(2);
        rewrite(saved.file.path(), bad.path(), {{"manifest.json", bytesOf(json::write(manifest))}});
        requireRefused(bad.path(), "not listed in order");
    }
    SECTION("a face corner naming the vertex one past the last") {
        const Mesh quad = unitQuad();
        std::vector<uint8_t> blob = io::encodeMeshBlob(quad);
        const std::size_t corner0 = 32 + quad.positions.size() * 12 + quad.faces.size() * 8;
        blob[corner0] = static_cast<uint8_t>(quad.positions.size()); // == the vertex count
        CHECK_FALSE(io::decodeMeshBlob(blob, error));
        CHECK(error.find("names a vertex the mesh does not have") != std::string::npos);
    }
    SECTION("offset blocks out of order or repeated") {
        std::vector<Vec3> offsets(200);
        offsets[0] = Vec3{1.0f, 0.0f, 0.0f};
        offsets[130] = Vec3{0.0f, 1.0f, 0.0f};
        std::vector<uint8_t> blob = io::encodeOffsetsBlob(offsets);
        REQUIRE(io::decodeOffsetsDense(blob, offsets.size(), error));
        // Blocks 0 and 2 are stored: index words at 24 and 24 + 4 + 768.
        const std::size_t second = 24 + 4 + 64 * 12;
        std::vector<uint8_t> swapped = blob;
        swapped[24] = 2;
        swapped[second] = 0;
        CHECK_FALSE(io::decodeOffsetsDense(swapped, offsets.size(), error));
        CHECK(error.find("out of order") != std::string::npos);
        std::vector<uint8_t> repeated = blob;
        repeated[second] = 0;
        CHECK_FALSE(io::decodeOffsetsSparse(repeated, offsets.size(), error));
        CHECK(error.find("out of order") != std::string::npos);
    }
    // Audit 2026-11-25 M2: positions and masks were checked, offsets were not.
    SECTION("an offset that is not a number, or is infinite") {
        std::vector<Vec3> offsets(64);
        offsets[0] = Vec3{1.0f, 0.0f, 0.0f};
        std::vector<uint8_t> blob = io::encodeOffsetsBlob(offsets);
        REQUIRE(io::decodeOffsetsDense(blob, offsets.size(), error));
        // The first value's x is at 24 + 4; its last two bytes make it a NaN or an infinity.
        std::vector<uint8_t> notANumber = blob;
        notANumber[30] = 0xC0;
        notANumber[31] = 0x7F;
        CHECK_FALSE(io::decodeOffsetsDense(notANumber, offsets.size(), error));
        CHECK(error.find("not a finite number") != std::string::npos);
        std::vector<uint8_t> infinite = blob;
        infinite[30] = 0x80;
        infinite[31] = 0x7F;
        CHECK_FALSE(io::decodeOffsetsSparse(infinite, offsets.size(), error));
        CHECK(error.find("not a finite number") != std::string::npos);
    }
}

} // namespace cumadh
