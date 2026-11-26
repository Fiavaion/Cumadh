#include "io/ply.h"
#include "io/temp_file.h"
#include "test_printers.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <string>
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

// Appends `value` to `out` in the given byte order.
template <typename T>
void put(std::string& out, T value, std::endian order) {
    auto bytes = std::bit_cast<std::array<char, sizeof(T)>>(value);
    if (order != std::endian::native) {
        std::reverse(bytes.begin(), bytes.end());
    }
    out.append(bytes.data(), bytes.size());
}

// A unit quad as two triangles, binary, with double coordinates, extra properties in
// the vertex and face elements, and a trailing element nobody reads.
std::string binaryQuadWithDoubles(std::endian order) {
    std::string out = "ply\n";
    out +=
        order == std::endian::little ? "format binary_little_endian 1.0\n" : "format binary_big_endian 1.0\n";
    out += "comment written by ply_test\n"
           "element vertex 4\n"
           "property float nx\n" // before x: property order must not matter
           "property double x\n"
           "property double y\n"
           "property double z\n"
           "property uchar red\n"
           "property float s\n"
           "property float t\n"
           "element face 2\n"
           "property uchar flags\n"
           "property list uchar int vertex_indices\n"
           "element edge 1\n"
           "property int vertex1\n"
           "property int vertex2\n"
           "end_header\n";

    const double positions[4][3] = {{0, 0, 0}, {1, 0, 0}, {1, 0.1, 0}, {0, 1, -2.5}};
    const float uvs[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (int v = 0; v < 4; ++v) {
        put(out, 0.5f, order); // nx
        put(out, positions[v][0], order);
        put(out, positions[v][1], order);
        put(out, positions[v][2], order);
        put(out, uint8_t{200}, order); // red
        put(out, uvs[v][0], order);
        put(out, uvs[v][1], order);
    }
    for (const auto& face : {std::array<int32_t, 3>{0, 1, 2}, std::array<int32_t, 3>{0, 2, 3}}) {
        put(out, uint8_t{7}, order); // flags
        put(out, uint8_t{3}, order);
        for (int32_t index : face) {
            put(out, index, order);
        }
    }
    put(out, int32_t{0}, order); // the edge element
    put(out, int32_t{1}, order);
    return out;
}

void checkBinaryQuad(const cumadh::io::MeshReadResult& result) {
    REQUIRE(result.ok());
    const Mesh& mesh = result.mesh;
    REQUIRE(mesh.positions.size() == 4);
    CHECK(mesh.positions[1] == Vec3{1, 0, 0});
    CHECK(mesh.positions[2] == Vec3{1, static_cast<float>(0.1), 0}); // double rounded to float
    CHECK(mesh.positions[3] == Vec3{0, 1, -2.5f});
    REQUIRE(mesh.faceCount() == 2);
    CHECK(faceVertices(mesh, 0) == std::vector<uint32_t>{0, 1, 2});
    CHECK(faceVertices(mesh, 1) == std::vector<uint32_t>{0, 2, 3});
    REQUIRE(mesh.uvs.size() == 6); // per-vertex s/t become per-corner UVs
    CHECK(mesh.uvs[2] == Vec2{1, 1});
    CHECK(mesh.uvs[5] == Vec2{0, 1});
}

} // namespace

TEST_CASE("PLY: ASCII with an extra property, a quad and u/v coordinates", "[io][ply]") {
    const std::string text = "ply\r\n"
                             "format ascii 1.0\r\n"
                             "comment Windows line endings\r\n"
                             "obj_info anything\r\n"
                             "element vertex 5\r\n"
                             "property float x\r\n"
                             "property float y\r\n"
                             "property float z\r\n"
                             "property uchar red\r\n"
                             "property float u\r\n"
                             "property float v\r\n"
                             "element face 2\r\n"
                             "property list uchar uint vertex_index\r\n"
                             "end_header\r\n"
                             "0 0 0 255 0 0\r\n"
                             "1 0 0 255 1 0\r\n"
                             "1 1 0 255 1 1\r\n"
                             "0 1 0 255 0 1\r\n"
                             "0.5 +2 -3e-2 0 0.5 0.5\r\n"
                             "4 0 1 2 3\r\n"
                             "3 2 4 3\r\n";

    const auto result = cumadh::io::readPly(text);
    REQUIRE(result.ok());
    const Mesh& mesh = result.mesh;
    REQUIRE(mesh.positions.size() == 5);
    CHECK(mesh.positions[4] == Vec3{0.5f, 2.0f, -3e-2f});
    REQUIRE(mesh.faceCount() == 2);
    CHECK(faceVertices(mesh, 0) == std::vector<uint32_t>{0, 1, 2, 3}); // quads stay quads
    CHECK(faceVertices(mesh, 1) == std::vector<uint32_t>{2, 4, 3});
    REQUIRE(mesh.uvs.size() == 7);
    CHECK(mesh.uvs[2] == Vec2{1, 1});
    CHECK(mesh.uvs[5] == Vec2{0.5f, 0.5f});
}

TEST_CASE("PLY: binary little endian with double coordinates", "[io][ply]") {
    checkBinaryQuad(cumadh::io::readPly(binaryQuadWithDoubles(std::endian::little)));
}

TEST_CASE("PLY: binary big endian with double coordinates", "[io][ply]") {
    checkBinaryQuad(cumadh::io::readPly(binaryQuadWithDoubles(std::endian::big)));
}

TEST_CASE("PLY: binary big endian with float coordinates and int/uint face lists", "[io][ply]") {
    const auto order = std::endian::big;
    std::string data = "ply\n"
                       "format binary_big_endian 1.0\n"
                       "element vertex 3\n"
                       "property float32 z\n"
                       "property float32 y\n"
                       "property float32 x\n"
                       "element face 1\n"
                       "property list int32 uint32 vertex_indices\n"
                       "end_header\n";
    for (const Vec3& p : {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{0, 1, 0.25f}}) {
        put(data, p.z, order);
        put(data, p.y, order);
        put(data, p.x, order);
    }
    put(data, int32_t{3}, order);
    for (uint32_t index : {2u, 1u, 0u}) {
        put(data, index, order);
    }

    const auto result = cumadh::io::readPly(data);
    REQUIRE(result.ok());
    CHECK(result.mesh.positions[2] == Vec3{0, 1, 0.25f});
    REQUIRE(result.mesh.faceCount() == 1);
    CHECK(faceVertices(result.mesh, 0) == std::vector<uint32_t>{2, 1, 0});
    CHECK(result.mesh.uvs.empty());
}

TEST_CASE("PLY: per-face texcoord lists become per-corner UVs", "[io][ply]") {
    const std::string text = "ply\n"
                             "format ascii 1.0\n"
                             "element vertex 3\n"
                             "property float x\n"
                             "property float y\n"
                             "property float z\n"
                             "element face 1\n"
                             "property list uchar int vertex_indices\n"
                             "property list uchar float texcoord\n"
                             "end_header\n"
                             "0 0 0\n1 0 0\n0 1 0\n"
                             "3 0 1 2 6 0 0 0.75 0 0 0.25\n";
    const auto result = cumadh::io::readPly(text);
    REQUIRE(result.ok());
    REQUIRE(result.mesh.uvs.size() == 3);
    CHECK(result.mesh.uvs[1] == Vec2{0.75f, 0});
    CHECK(result.mesh.uvs[2] == Vec2{0, 0.25f});
}

TEST_CASE("PLY: truncated data is an error, not a partial mesh", "[io][ply]") {
    std::string data = binaryQuadWithDoubles(std::endian::little);
    data.resize(data.size() - 10); // cuts into the second face (the edge element is 8 bytes)
    const auto result = cumadh::io::readPly(data);
    CHECK_FALSE(result.ok());
    CHECK_THAT(result.error,
               ContainsSubstring("element 'face' item 1") && ContainsSubstring("unexpected end of data"));
    CHECK(result.mesh.positions.empty());

    const std::string ascii = "ply\nformat ascii 1.0\nelement vertex 2\nproperty float x\n"
                              "property float y\nproperty float z\nend_header\n0 0 0\n1 1\n";
    CHECK_THAT(cumadh::io::readPly(ascii).error,
               ContainsSubstring("element 'vertex' item 1") && ContainsSubstring("unexpected end of data"));
}

TEST_CASE("PLY: malformed headers and data report what is wrong", "[io][ply]") {
    const std::string vertexHeader = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\n"
                                     "property float y\nproperty float z\n";
    const std::string triangle = "0 0 0\n1 0 0\n0 1 0\n";

    CHECK_THAT(cumadh::io::readPly("").error, ContainsSubstring("not a PLY file"));
    CHECK_THAT(cumadh::io::readPly("plx\nformat ascii 1.0\nend_header\n").error,
               ContainsSubstring("not a PLY file"));
    CHECK_THAT(cumadh::io::readPly(vertexHeader).error, ContainsSubstring("end_header"));
    CHECK_THAT(cumadh::io::readPly("ply\nformat ascii 2.0\nend_header\n").error,
               ContainsSubstring("header line 2") && ContainsSubstring("version"));
    CHECK_THAT(cumadh::io::readPly("ply\nformat ebcdic 1.0\nend_header\n").error,
               ContainsSubstring("unknown format"));
    CHECK_THAT(
        cumadh::io::readPly("ply\nformat ascii 1.0\nelement vertex 1\nproperty flaot x\nend_header\n").error,
        ContainsSubstring("header line 4") && ContainsSubstring("unknown property type 'flaot'"));
    CHECK_THAT(cumadh::io::readPly("ply\nformat ascii 1.0\nproperty float x\nend_header\n").error,
               ContainsSubstring("property before any element"));
    CHECK_THAT(cumadh::io::readPly("ply\nformat ascii 1.0\nelement vertex many\nend_header\n").error,
               ContainsSubstring("element <name> <count>"));
    CHECK_THAT(cumadh::io::readPly("ply\nelement vertex 0\nend_header\n").error, ContainsSubstring("format"));
    CHECK_THAT(cumadh::io::readPly("ply\nformat ascii 1.0\nelement face 0\n"
                                   "property list uchar int vertex_indices\nend_header\n")
                   .error,
               ContainsSubstring("no vertex element"));
    CHECK_THAT(
        cumadh::io::readPly("ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nend_header\n0\n")
            .error,
        ContainsSubstring("x, y and z"));

    const std::string faceHeader = "element face 1\nproperty list uchar int vertex_indices\nend_header\n";
    CHECK_THAT(cumadh::io::readPly(vertexHeader + faceHeader + triangle + "3 0 1 7\n").error,
               ContainsSubstring("out of range"));
    CHECK_THAT(cumadh::io::readPly(vertexHeader + faceHeader + triangle + "3 0 1 -1\n").error,
               ContainsSubstring("invalid vertex index"));
    CHECK_THAT(cumadh::io::readPly(vertexHeader + faceHeader + triangle + "2 0 1\n").error,
               ContainsSubstring("three vertices"));
    CHECK_THAT(cumadh::io::readPly(vertexHeader + faceHeader + "0 0 0\n1 x 0\n0 1 0\n3 0 1 2\n").error,
               ContainsSubstring("element 'vertex' item 1") && ContainsSubstring("invalid number 'x'"));
    CHECK_THAT(cumadh::io::readPly(vertexHeader +
                                   "element face 1\nproperty int vertex_indices\nend_header\n" + triangle +
                                   "0\n")
                   .error,
               ContainsSubstring("vertex_indices"));
}

TEST_CASE("PLY: loads from a file", "[io][ply]") {
    const cumadh::test::TempFile file("cumadh_ply_load", ".ply");
    REQUIRE(cumadh::test::writeFile(file.path(), binaryQuadWithDoubles(std::endian::little)));
    checkBinaryQuad(cumadh::io::loadPlyFile(file.path()));

    CHECK_THAT(cumadh::io::loadPlyFile(file.path().parent_path() / "cumadh_no_such_file_5d1c.ply").error,
               ContainsSubstring("cumadh_no_such_file_5d1c.ply"));
}

TEST_CASE("PLY: non-finite positions are refused", "[io][ply]") {
    const std::string header = "ply\nformat ascii 1.0\nelement vertex 3\nproperty float x\nproperty float y\n"
                               "property double z\nelement face 1\nproperty list uchar int vertex_indices\n"
                               "end_header\n";
    CHECK_THAT(cumadh::io::readPly(header + "0 0 0\n1 inf 0\n0 1 0\n3 0 1 2\n").error,
               ContainsSubstring("item 1") && ContainsSubstring("not a finite number"));
    CHECK_THAT(cumadh::io::readPly(header + "0 0 0\n1 0 nan\n0 1 0\n3 0 1 2\n").error,
               ContainsSubstring("not a finite number"));
    // A double beyond the float range would become infinity.
    const auto result = cumadh::io::readPly(header + "0 0 0\n1 0 1e300\n0 1 0\n3 0 1 2\n");
    CHECK_THAT(result.error, ContainsSubstring("not a finite number"));
    CHECK(result.mesh.positions.empty());
}
