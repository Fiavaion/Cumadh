#include "io/stl.h"
#include "io/temp_file.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

using Catch::Matchers::ContainsSubstring;
using cumadh::Mesh;
using cumadh::Vec3;

namespace {

constexpr Vec3 kCubeCorners[8] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0},
                                  {0, 0, 1}, {1, 0, 1}, {1, 1, 1}, {0, 1, 1}};
constexpr uint32_t kCubeTriangles[12][3] = {{0, 2, 1}, {0, 3, 2}, {4, 5, 6}, {4, 6, 7}, {0, 1, 5}, {0, 5, 4},
                                            {1, 2, 6}, {1, 6, 5}, {2, 3, 7}, {2, 7, 6}, {3, 0, 4}, {3, 4, 7}};

void appendFloat(std::string& out, float value) {
    char buffer[32];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

std::string asciiCube() {
    std::string out = "solid cube\n";
    for (const auto& triangle : kCubeTriangles) {
        out += "  facet normal 0 0 0\n    outer loop\n";
        for (uint32_t corner : triangle) {
            const Vec3& p = kCubeCorners[corner];
            out += "      vertex ";
            appendFloat(out, p.x);
            out += ' ';
            appendFloat(out, p.y);
            out += ' ';
            appendFloat(out, p.z);
            out += '\n';
        }
        out += "    endloop\n  endfacet\n";
    }
    out += "endsolid cube\n";
    return out;
}

template <typename T>
void putLittle(std::string& out, T value) {
    auto bytes = std::bit_cast<std::array<char, sizeof(T)>>(value);
    if constexpr (std::endian::native != std::endian::little) {
        std::reverse(bytes.begin(), bytes.end());
    }
    out.append(bytes.data(), bytes.size());
}

// Binary STL of the cube. `header` is padded with spaces to 80 bytes.
std::string binaryCube(std::string_view header) {
    std::string out(header);
    out.resize(80, ' ');
    putLittle(out, uint32_t{12});
    for (const auto& triangle : kCubeTriangles) {
        for (int i = 0; i < 3; ++i) {
            putLittle(out, 0.0f); // facet normal
        }
        for (uint32_t corner : triangle) {
            putLittle(out, kCubeCorners[corner].x);
            putLittle(out, kCubeCorners[corner].y);
            putLittle(out, kCubeCorners[corner].z);
        }
        putLittle(out, uint16_t{0}); // attribute word
    }
    return out;
}

// The cube must come back welded: 8 shared vertices, 12 triangles, each triangle still
// at its original corner positions in its original winding.
void checkWeldedCube(const cumadh::io::MeshReadResult& result) {
    REQUIRE(result.ok());
    const Mesh& mesh = result.mesh;
    CHECK(mesh.vertexCount() == 8);
    REQUIRE(mesh.faceCount() == 12);
    for (uint32_t f = 0; f < 12; ++f) {
        const auto vertices = mesh.faceVertices(f);
        REQUIRE(vertices.size() == 3);
        for (std::size_t i = 0; i < 3; ++i) {
            CHECK(mesh.positions[vertices[i]] == kCubeCorners[kCubeTriangles[f][i]]);
        }
    }
    CHECK(mesh.uvs.empty());
}

} // namespace

TEST_CASE("STL: ASCII cube is welded to 8 vertices and 12 triangles", "[io][stl]") {
    checkWeldedCube(cumadh::io::readStl(asciiCube()));
}

TEST_CASE("STL: binary cube is welded to 8 vertices and 12 triangles", "[io][stl]") {
    checkWeldedCube(cumadh::io::readStl(binaryCube("binary STL written by stl_test")));
}

TEST_CASE("STL: a binary file whose header starts with 'solid' is still binary", "[io][stl]") {
    // Many exporters do this; the size-from-count check must win over the keyword.
    checkWeldedCube(cumadh::io::readStl(binaryCube("solid cube (but binary)")));
}

TEST_CASE("STL: +0 and -0 weld; nearly equal positions do not", "[io][stl]") {
    const std::string text = "solid s\n"
                             "facet normal 0 0 1\nouter loop\n"
                             "vertex 0 0 0\nvertex 1 0 0\nvertex 0 1 0\n"
                             "endloop\nendfacet\n"
                             "facet normal 0 0 1\nouter loop\n"
                             "vertex -0 0 0\nvertex 1.0000001 0 0\nvertex 0 1 -0\n"
                             "endloop\nendfacet\n"
                             "endsolid s\n";
    const auto result = cumadh::io::readStl(text);
    REQUIRE(result.ok());
    CHECK(result.mesh.vertexCount() == 4); // only 1.0000001 is new
    CHECK(result.mesh.faceCount() == 2);
}

TEST_CASE("STL: truncated and malformed files are errors", "[io][stl]") {
    std::string truncated = binaryCube("binary");
    truncated.resize(truncated.size() - 50);
    CHECK_THAT(cumadh::io::readStl(truncated).error,
               ContainsSubstring("truncated") && ContainsSubstring("12 triangles"));

    CHECK_THAT(cumadh::io::readStl("tiny").error, ContainsSubstring("not an STL file"));
    CHECK_THAT(cumadh::io::readStl("solid s\nfacet normal 0 0 1\nouter loop\nvertex 1 2\n").error,
               ContainsSubstring("line 4") && ContainsSubstring("three numbers"));
    CHECK_THAT(cumadh::io::readStl("solid s\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\n").error,
               ContainsSubstring("end of file"));
    CHECK_THAT(cumadh::io::readStl("solid s\nouter loop\nvertex 0 0 0\nvertex 1 0 0\nendloop\n").error,
               ContainsSubstring("line 5") && ContainsSubstring("three vertices"));
    CHECK_THAT(cumadh::io::readStl("solid s\nvertex 0 0 0\n").error, ContainsSubstring("outside"));
    CHECK_THAT(cumadh::io::readStl("solid s\nfacet banana\n").error, ContainsSubstring("facet normal"));
    CHECK_THAT(cumadh::io::readStl("solid s\nwibble\n").error, ContainsSubstring("unknown keyword 'wibble'"));

    // A truncated binary file that starts with "solid" fails the size check, so it is
    // read as ASCII, which then fails on its binary bytes rather than succeeding.
    std::string truncatedSolid = binaryCube("solid cube");
    truncatedSolid.resize(truncatedSolid.size() - 50);
    CHECK_FALSE(cumadh::io::readStl(truncatedSolid).ok());
}

TEST_CASE("STL: loads from a file", "[io][stl]") {
    const cumadh::test::TempFile file("cumadh_stl_load", ".stl");
    REQUIRE(cumadh::test::writeFile(file.path(), binaryCube("solid")));
    checkWeldedCube(cumadh::io::loadStlFile(file.path()));
}

TEST_CASE("STL: non-finite positions are refused", "[io][stl]") {
    CHECK_THAT(cumadh::io::readStl("solid s\nfacet normal 0 0 1\nouter loop\nvertex 0 0 0\nvertex inf 0 0\n"
                                   "vertex 0 1 0\nendloop\nendfacet\nendsolid s\n")
                   .error,
               ContainsSubstring("line 5") && ContainsSubstring("not a finite number"));

    std::string binary = binaryCube("binary");
    // The first corner of the fifth triangle: prefix, 4 triangles, the normal.
    const std::size_t offset = 84 + 4 * 50 + 12;
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const auto bytes = std::bit_cast<std::array<char, 4>>(nan);
    std::copy(bytes.begin(), bytes.end(), binary.begin() + static_cast<std::ptrdiff_t>(offset + 4));
    const auto result = cumadh::io::readStl(binary);
    CHECK_THAT(result.error, ContainsSubstring("triangle 5") && ContainsSubstring("not a finite number"));
    CHECK(result.mesh.positions.empty());
}
