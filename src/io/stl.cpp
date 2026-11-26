#include "io/stl.h"

#include "io/byte_order.h"
#include "io/file_util.h"

#include <fast_float/fast_float.h>

#include <algorithm>
#include <bit>
#include <cstdint>
#include <string>
#include <system_error>
#include <unordered_map>
#include <utility>
#include <vector>

namespace cumadh::io {
namespace {

constexpr std::size_t kBinaryHeaderSize = 80;
constexpr std::size_t kBinaryPrefixSize = 84;   // header + uint32 triangle count
constexpr std::size_t kBinaryTriangleSize = 50; // normal, 3 corners, uint16 attribute

// ---- Welding -----------------------------------------------------------------

// Maps each distinct position to one vertex index, so that corners STL stores
// separately become shared vertices. Positions are compared bit for bit, with +0 and
// -0 treated as the same value (they compare equal as floats).
class VertexWelder {
  public:
    explicit VertexWelder(Mesh& mesh) : m_mesh(mesh) {}

    void reserve(std::size_t vertices) { m_indices.reserve(vertices); }

    uint32_t add(const Vec3& position) {
        const Key key{bits(position.x), bits(position.y), bits(position.z)};
        const auto [it, inserted] =
            m_indices.try_emplace(key, static_cast<uint32_t>(m_mesh.positions.size()));
        if (inserted) {
            m_mesh.positions.push_back(position);
        }
        return it->second;
    }

  private:
    struct Key {
        uint32_t x = 0;
        uint32_t y = 0;
        uint32_t z = 0;

        friend bool operator==(const Key&, const Key&) = default;
    };

    struct KeyHash {
        std::size_t operator()(const Key& key) const {
            // Mix each 32-bit component into a 64-bit state (multiply-xorshift).
            uint64_t h = 0;
            for (const uint32_t part : {key.x, key.y, key.z}) {
                h = (h ^ part) * 0x9E3779B97F4A7C15ull;
                h ^= h >> 29;
            }
            return static_cast<std::size_t>(h);
        }
    };

    static uint32_t bits(float value) { return value == 0.0f ? 0u : std::bit_cast<uint32_t>(value); }

    Mesh& m_mesh;
    std::unordered_map<Key, uint32_t, KeyHash> m_indices;
};

// ---- Binary ------------------------------------------------------------------

uint32_t binaryTriangleCount(std::string_view data) {
    return detail::loadScalar<uint32_t>(data.data() + kBinaryHeaderSize, std::endian::little);
}

uint64_t binarySizeFor(uint32_t triangles) {
    return kBinaryPrefixSize + static_cast<uint64_t>(triangles) * kBinaryTriangleSize;
}

Vec3 loadVec3(const char* bytes) {
    return Vec3{detail::loadScalar<float>(bytes, std::endian::little),
                detail::loadScalar<float>(bytes + 4, std::endian::little),
                detail::loadScalar<float>(bytes + 8, std::endian::little)};
}

std::string readBinary(std::string_view data, Mesh& mesh) {
    const uint32_t triangles = binaryTriangleCount(data);
    const uint64_t needed = binarySizeFor(triangles);
    if (data.size() < needed) {
        return "binary STL is truncated: the header promises " + std::to_string(triangles) + " triangles (" +
               std::to_string(needed) + " bytes) but the file has " + std::to_string(data.size()) + " bytes";
    }

    VertexWelder welder(mesh);
    welder.reserve(triangles / 2 + 3); // a closed triangle mesh has about half as many vertices
    mesh.faces.reserve(triangles);
    mesh.corners.reserve(static_cast<std::size_t>(triangles) * 3);
    const char* triangle = data.data() + kBinaryPrefixSize;
    for (uint32_t i = 0; i < triangles; ++i, triangle += kBinaryTriangleSize) {
        // Bytes 0-11: facet normal (ignored). 12-47: three corners. 48-49: attribute word.
        const Vec3 corners[3] = {loadVec3(triangle + 12), loadVec3(triangle + 24), loadVec3(triangle + 36)};
        for (const Vec3& corner : corners) {
            if (!detail::isFinitePosition(corner)) {
                return "triangle " + std::to_string(i + 1) + ": " + std::string(detail::kNonFinitePosition);
            }
        }
        const uint32_t a = welder.add(corners[0]);
        const uint32_t b = welder.add(corners[1]);
        const uint32_t c = welder.add(corners[2]);
        mesh.addFace({a, b, c});
    }
    return {};
}

// ---- ASCII -------------------------------------------------------------------

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

std::string_view nextToken(std::string_view& rest) {
    std::size_t begin = 0;
    while (begin < rest.size() && isSpace(rest[begin])) {
        ++begin;
    }
    std::size_t end = begin;
    while (end < rest.size() && !isSpace(rest[end])) {
        ++end;
    }
    const std::string_view token = rest.substr(begin, end - begin);
    rest.remove_prefix(end);
    return token;
}

bool parseFloat(std::string_view token, float& out) {
    if (!token.empty() && token.front() == '+') {
        token.remove_prefix(1);
    }
    if (token.empty()) {
        return false;
    }
    const char* end = token.data() + token.size();
    const auto [ptr, ec] = fast_float::from_chars(token.data(), end, out);
    return ec == std::errc{} && ptr == end;
}

bool parseVec3(std::string_view& rest, Vec3& out) {
    return parseFloat(nextToken(rest), out.x) && parseFloat(nextToken(rest), out.y) &&
           parseFloat(nextToken(rest), out.z) && nextToken(rest).empty();
}

// One line of ASCII STL. `loop` collects the corners between "outer loop" and "endloop".
std::string parseAsciiLine(std::string_view line, bool& inLoop, std::vector<Vec3>& loop, VertexWelder& welder,
                           Mesh& mesh, std::vector<uint32_t>& faceVerts) {
    const std::string_view keyword = nextToken(line);
    Vec3 value;
    if (keyword == "vertex") {
        if (!inLoop) {
            return "'vertex' outside an 'outer loop'";
        }
        if (!parseVec3(line, value)) {
            return "expected three numbers after 'vertex'";
        }
        if (!detail::isFinitePosition(value)) {
            return std::string(detail::kNonFinitePosition);
        }
        loop.push_back(value);
    } else if (keyword == "facet") {
        if (nextToken(line) != "normal" || !parseVec3(line, value)) {
            return "expected 'facet normal <x> <y> <z>'";
        }
    } else if (keyword == "outer") {
        if (nextToken(line) != "loop" || inLoop) {
            return "expected 'outer loop'";
        }
        inLoop = true;
        loop.clear();
    } else if (keyword == "endloop") {
        if (!inLoop) {
            return "'endloop' without 'outer loop'";
        }
        if (loop.size() < 3) {
            return "a facet needs at least three vertices";
        }
        faceVerts.clear();
        for (const Vec3& corner : loop) {
            faceVerts.push_back(welder.add(corner));
        }
        mesh.addFace(faceVerts);
        inLoop = false;
    } else if (!keyword.empty() && keyword != "solid" && keyword != "endfacet" && keyword != "endsolid") {
        return "unknown keyword '" + std::string(keyword) + "'";
    }
    // "solid <name>", "endfacet" and "endsolid <name>" carry nothing we keep.
    return {};
}

std::string readAscii(std::string_view text, Mesh& mesh) {
    VertexWelder welder(mesh);
    std::vector<Vec3> loop;
    std::vector<uint32_t> faceVerts;
    bool inLoop = false;
    std::size_t lineNumber = 0;
    while (!text.empty()) {
        const std::size_t newline = text.find('\n');
        const std::string_view line = text.substr(0, newline);
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        ++lineNumber;
        if (std::string error = parseAsciiLine(line, inLoop, loop, welder, mesh, faceVerts); !error.empty()) {
            return "line " + std::to_string(lineNumber) + ": " + error;
        }
    }
    if (inLoop) {
        return "unexpected end of file inside a facet";
    }
    return {};
}

// True if the text, after any byte-order mark and leading whitespace, starts "solid".
bool startsWithSolid(std::string_view data) {
    constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
    if (data.starts_with(kUtf8Bom)) {
        data.remove_prefix(kUtf8Bom.size());
    }
    const std::size_t first = data.find_first_not_of(" \t\r\n");
    return first != std::string_view::npos && data.substr(first).starts_with("solid");
}

} // namespace

MeshReadResult readStl(std::string_view data) {
    MeshReadResult result;
    const bool sizeMatchesBinary =
        data.size() >= kBinaryPrefixSize && binarySizeFor(binaryTriangleCount(data)) == data.size();

    std::string error;
    if (sizeMatchesBinary) {
        error = readBinary(data, result.mesh);
    } else if (startsWithSolid(data)) {
        error = readAscii(data, result.mesh);
    } else if (data.size() < kBinaryPrefixSize) {
        error = "not an STL file: too short for binary STL and does not start with 'solid'";
    } else {
        error = readBinary(data, result.mesh); // some writers pad the end of the file
    }
    if (error.empty() && result.mesh.faces.empty()) {
        // Also what a damaged binary file beginning "solid" looks like when read as text.
        error = "the STL file contains no triangles";
    }

    if (!error.empty()) {
        result.error = std::move(error);
        result.mesh = Mesh{};
    }
    return result;
}

MeshReadResult loadStlFile(const std::filesystem::path& path) {
    std::string data;
    if (std::string error = detail::readWholeFile(path, data); !error.empty()) {
        return MeshReadResult{Mesh{}, std::move(error)};
    }
    return readStl(data);
}

} // namespace cumadh::io
