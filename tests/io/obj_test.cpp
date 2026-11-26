#include "io/obj.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <random>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cumadh::Mesh;
using cumadh::Vec2;
using cumadh::Vec3;

namespace {

std::vector<uint32_t> faceVertices(const Mesh& mesh, uint32_t face) {
    const auto span = mesh.faceVertices(face);
    return {span.begin(), span.end()};
}

// A temp-file path no other test run (or build configuration running in parallel) uses.
std::filesystem::path uniqueTempPath(std::string_view stem) {
    std::random_device device;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    return std::filesystem::temp_directory_path() /
           (std::string(stem) + "_" + std::to_string(device()) + "_" + std::to_string(ticks) + ".obj");
}

std::string fromUtf8(const std::u8string& text) { return std::string(text.begin(), text.end()); }

// A deterministic stream of finite floats covering the whole range: random bit
// patterns (so every exponent, subnormals and both zero signs appear), with
// infinities and NaNs rejected because they have no single bit pattern in text.
class FiniteFloatSource {
  public:
    float next() {
        for (;;) {
            const float value = std::bit_cast<float>(static_cast<uint32_t>(m_random()));
            if (std::isfinite(value)) {
                return value;
            }
        }
    }

  private:
    std::mt19937 m_random{20260927u};
};

// side x side vertices on a grid, (side - 1)^2 quads, positions from FiniteFloatSource
// plus a few hand-picked awkward values at the start.
Mesh makeLargeGridMesh(uint32_t side) {
    Mesh mesh;
    mesh.positions.reserve(static_cast<std::size_t>(side) * side);

    const float awkward[] = {
        -0.0f,
        0.1f,
        1.0f / 3.0f,
        std::numeric_limits<float>::denorm_min(),
        -std::numeric_limits<float>::denorm_min(),
        std::numeric_limits<float>::min(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::lowest(),
        16777217.0f, // 2^24 + 1 rounds to 2^24 in float
    };
    for (float value : awkward) {
        mesh.positions.push_back(Vec3{value, -value, value * 0.5f});
    }

    FiniteFloatSource source;
    while (mesh.positions.size() < static_cast<std::size_t>(side) * side) {
        mesh.positions.push_back(Vec3{source.next(), source.next(), source.next()});
    }

    for (uint32_t row = 0; row + 1 < side; ++row) {
        for (uint32_t col = 0; col + 1 < side; ++col) {
            const uint32_t v = row * side + col;
            mesh.addFace({v, v + 1, v + side + 1, v + side});
        }
    }
    return mesh;
}

} // namespace

TEST_CASE("OBJ: reads vertices and faces, skipping what it does not use", "[io][obj]") {
    const std::string text = "# a triangle\r\n"
                             "mtllib scene.mtl\r\n"
                             "o Triangle\r\n"
                             "v 0 0 0\r\n"
                             "v 1.5 0 0 1.0\r\n"            // optional w is ignored
                             "v 0 +2 -3e-2 0.2 0.3 0.4\r\n" // vertex colours are ignored
                             "\r\n"
                             "vn 0 0 1\r\n"
                             "s off\r\n"
                             "f 1 2 3\r\n";

    const auto result = cumadh::io::readObj(text);
    REQUIRE(result.ok());
    const Mesh& mesh = result.mesh;
    REQUIRE(mesh.positions.size() == 3);
    CHECK(mesh.positions[1] == Vec3{1.5f, 0.0f, 0.0f});
    CHECK(mesh.positions[2] == Vec3{0.0f, 2.0f, -3e-2f});
    REQUIRE(mesh.faceCount() == 1);
    CHECK(faceVertices(mesh, 0) == std::vector<uint32_t>{0, 1, 2});
    CHECK(mesh.uvs.empty());
}

TEST_CASE("OBJ: all face index forms, negative indices and per-corner UVs", "[io][obj]") {
    const std::string text = "v 0 0 0\n"
                             "v 1 0 0\n"
                             "v 1 1 0\n"
                             "v 0 1 0\n"
                             "vt 0 0\n"
                             "vt 1 0\n"
                             "vt 1 1\n"
                             "vn 0 0 1\n"
                             "f -4/1/1 -3/2/1 -2/3/1\n" // relative indices, v/t/n
                             "f 1//1 3//1 4//1\n"       // v//n: no UVs on this face
                             "f 1/1 2/2 3/3 4/2\n";     // v/t

    const auto result = cumadh::io::readObj(text);
    REQUIRE(result.ok());
    const Mesh& mesh = result.mesh;
    REQUIRE(mesh.faceCount() == 3);
    CHECK(faceVertices(mesh, 0) == std::vector<uint32_t>{0, 1, 2});
    CHECK(faceVertices(mesh, 1) == std::vector<uint32_t>{0, 2, 3});
    CHECK(faceVertices(mesh, 2) == std::vector<uint32_t>{0, 1, 2, 3});

    REQUIRE(mesh.uvs.size() == mesh.corners.size());
    CHECK(mesh.uvs[2] == Vec2{1.0f, 1.0f});
    CHECK(mesh.uvs[3] == Vec2{}); // face without UVs gets (0, 0)
    CHECK(mesh.uvs[9] == Vec2{1.0f, 0.0f});
}

TEST_CASE("OBJ: malformed input reports the line", "[io][obj]") {
    CHECK_THAT(cumadh::io::readObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 9\n").error,
               ContainsSubstring("line 4") && ContainsSubstring("vertex index"));
    CHECK_THAT(cumadh::io::readObj("v 0 0 0\nv 1 0 0\nf 1 2\n").error, ContainsSubstring("three vertices"));
    CHECK_THAT(cumadh::io::readObj("v 1 x 2\n").error, ContainsSubstring("line 1"));
    CHECK_THAT(cumadh::io::readObj("v 0 0 0\nf 0 1 1\n").error,
               ContainsSubstring("vertex index")); // 0 is invalid
    CHECK_THAT(cumadh::io::readObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1/4 2/1 3/1\nvt 0 0\n").error,
               ContainsSubstring("texture coordinate"));
}

TEST_CASE("OBJ: byte-order mark and trailing comments", "[io][obj]") {
    const std::string text = "\xEF\xBB\xBF# exported with a BOM\n"
                             "v 0 0 0 # origin\n"
                             "v 1 0 0\t# x axis\n"
                             "v 0 1 0#no space before the comment\n"
                             "vt 0.5 0.5 # centre\n"
                             "f 1/1 2/1 3/1 # the only face\n";
    const auto result = cumadh::io::readObj(text);
    REQUIRE(result.ok());
    CHECK(result.mesh.positions.size() == 3);
    CHECK(result.mesh.positions[2] == Vec3{0.0f, 1.0f, 0.0f});
    REQUIRE(result.mesh.faceCount() == 1);
    CHECK(result.mesh.uvs[0] == Vec2{0.5f, 0.5f});
}

TEST_CASE("OBJ: extra numbers on v and vt lines", "[io][obj]") {
    // Accepted: w, or an RGB colour, after x y z; w after u v.
    CHECK(cumadh::io::readObj("v 1 2 3 1\n").ok());
    CHECK(cumadh::io::readObj("v 1 2 3 0.5 0.25 1\n").ok());
    CHECK(cumadh::io::readObj("vt 0.5 0.5 0\n").ok());

    // Rejected: anything that is neither, or is not a number at all.
    CHECK_THAT(cumadh::io::readObj("v 1 2 3 x\n").error,
               ContainsSubstring("line 1") && ContainsSubstring("'v'"));
    CHECK_THAT(cumadh::io::readObj("v 1 2 3 4 5\n").error, ContainsSubstring("'v'"));
    CHECK_THAT(cumadh::io::readObj("v 1 2 3 0.5 0.25 1 1\n").error, ContainsSubstring("'v'"));
    CHECK_THAT(cumadh::io::readObj("vt 0 0 0 0\n").error, ContainsSubstring("'vt'"));
    CHECK_THAT(cumadh::io::readObj("vt 0 0 z\n").error, ContainsSubstring("'vt'"));
}

TEST_CASE("OBJ: subnormal and extreme values parse exactly", "[io][obj]") {
    // Parsed text must give the correctly rounded float on every standard library.
    const auto result = cumadh::io::readObj("v 1e-45 1e-39 -1.4e-45\nv 3.4028235e38 1.17549435e-38 -0\n");
    REQUIRE(result.ok());
    const Vec3& tiny = result.mesh.positions[0];
    CHECK(std::bit_cast<uint32_t>(tiny.x) ==
          std::bit_cast<uint32_t>(std::numeric_limits<float>::denorm_min()));
    CHECK(std::bit_cast<uint32_t>(tiny.y) == std::bit_cast<uint32_t>(1e-39f));
    CHECK(std::bit_cast<uint32_t>(tiny.z) ==
          std::bit_cast<uint32_t>(-std::numeric_limits<float>::denorm_min()));
    const Vec3& big = result.mesh.positions[1];
    CHECK(big.x == std::numeric_limits<float>::max());
    CHECK(big.y == std::numeric_limits<float>::min());
    CHECK(std::bit_cast<uint32_t>(big.z) == 0x80000000u);
}

TEST_CASE("OBJ: file errors name the path in UTF-8", "[io][obj]") {
    const std::filesystem::path missing =
        std::filesystem::temp_directory_path() / std::u8string(u8"cumadh_missing_cré_ábhar.obj");
    const auto result = cumadh::io::loadObjFile(missing);
    CHECK_FALSE(result.ok());
    CHECK_THAT(result.error, ContainsSubstring(fromUtf8(u8"cumadh_missing_cré_ábhar.obj")));
}

TEST_CASE("OBJ: saving replaces the file and leaves no temporary behind", "[io][obj]") {
    const std::filesystem::path path = uniqueTempPath("cumadh_obj_save");
    std::filesystem::path tempPath = path;
    tempPath += ".tmp";

    Mesh first;
    first.positions = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    first.addFace({0, 1, 2});
    Mesh second = first;
    second.positions.push_back({1, 1, 0});
    second.addFace({1, 3, 2});

    std::string error;
    REQUIRE(cumadh::io::saveObjFile(path, first, error));
    REQUIRE(cumadh::io::saveObjFile(path, second, error)); // overwrites an existing file
    CHECK_FALSE(std::filesystem::exists(tempPath));

    const auto loaded = cumadh::io::loadObjFile(path);
    std::filesystem::remove(path);
    REQUIRE(loaded.ok());
    CHECK(loaded.mesh.positions == second.positions);
    CHECK(loaded.mesh.faceCount() == 2);

    // A directory that does not exist: the save fails cleanly and says where.
    const std::filesystem::path impossible = path.parent_path() / "cumadh_no_such_dir_7f3a" / "mesh.obj";
    CHECK_FALSE(cumadh::io::saveObjFile(impossible, first, error));
    CHECK_THAT(error, ContainsSubstring("cumadh_no_such_dir_7f3a"));
}

TEST_CASE("OBJ: write then read reproduces a mesh with UVs", "[io][obj]") {
    Mesh mesh;
    mesh.positions = {{0.1f, 0.2f, 0.3f}, {1e-7f, -4.5f, 1e20f}, {-0.0f, 7.0f, 3.14159265f}, {2, 2, 2}};
    mesh.addFace({0, 1, 2});
    mesh.addFace({0, 2, 3});
    mesh.uvs = {{0, 0}, {1, 0}, {1, 1}, {0.25f, 0.75f}, {0.5f, 0.5f}, {1.0f / 3.0f, 0.1f}};

    const auto result = cumadh::io::readObj(cumadh::io::writeObj(mesh));
    REQUIRE(result.ok());
    CHECK(result.mesh.positions == mesh.positions);
    CHECK(result.mesh.faces == mesh.faces);
    CHECK(result.mesh.corners == mesh.corners);
    CHECK(result.mesh.uvs == mesh.uvs);
    CHECK(std::signbit(result.mesh.positions[2].x)); // -0 stays negative zero
}

// PRD M0 acceptance: "OBJ round-trip test on a 1 M-vertex mesh preserves positions
// bit-exactly". Positions are compared as raw bit patterns, never with a tolerance.
TEST_CASE("OBJ: 1M-vertex file round trip is bit-exact", "[io][obj][large]") {
    const uint32_t side = 1000;
    const Mesh original = makeLargeGridMesh(side);
    REQUIRE(original.positions.size() >= 1'000'000);

    const std::filesystem::path path = uniqueTempPath("cumadh_obj_roundtrip_1m");
    std::string error;
    REQUIRE(cumadh::io::saveObjFile(path, original, error));
    const auto result = cumadh::io::loadObjFile(path);
    std::filesystem::remove(path);
    REQUIRE(result.ok());
    const Mesh& loaded = result.mesh;

    REQUIRE(loaded.positions.size() == original.positions.size());
    std::size_t mismatchedComponents = 0;
    for (std::size_t i = 0; i < original.positions.size(); ++i) {
        const Vec3& a = original.positions[i];
        const Vec3& b = loaded.positions[i];
        mismatchedComponents += std::bit_cast<uint32_t>(a.x) != std::bit_cast<uint32_t>(b.x);
        mismatchedComponents += std::bit_cast<uint32_t>(a.y) != std::bit_cast<uint32_t>(b.y);
        mismatchedComponents += std::bit_cast<uint32_t>(a.z) != std::bit_cast<uint32_t>(b.z);
    }
    CHECK(mismatchedComponents == 0);
    CHECK(loaded.faces == original.faces);
    CHECK(loaded.corners == original.corners);
}

TEST_CASE("OBJ: non-finite positions are refused", "[io][obj]") {
    // One infinite vertex would make the bounds, and so the camera, unusable.
    for (const char* text : {"v 0 0 0\nv inf 0 0\n", "v 0 nan 0\n", "v 0 0 -infinity\n", "v 1e39 0 0\n"}) {
        INFO(text);
        const auto result = cumadh::io::readObj(text);
        CHECK_FALSE(result.ok());
        CHECK(result.mesh.positions.empty());
    }
    CHECK_THAT(cumadh::io::readObj("v 0 0 0\nv inf 0 0\n").error,
               ContainsSubstring("line 2") && ContainsSubstring("not a finite number"));
}
