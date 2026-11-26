#include "io/ply.h"

#include "io/byte_order.h"
#include "io/file_util.h"

#include <fast_float/fast_float.h>

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace cumadh::io {
namespace {

// ---- Header ------------------------------------------------------------------

enum class Format { Ascii, BinaryLittleEndian, BinaryBigEndian };

enum class ScalarType { Int8, UInt8, Int16, UInt16, Int32, UInt32, Float32, Float64 };

struct TypeName {
    std::string_view name;
    ScalarType type;
};

// The PLY spec's original names and the sized names most writers use today.
constexpr TypeName kTypeNames[] = {
    {"char", ScalarType::Int8},       {"int8", ScalarType::Int8},       {"uchar", ScalarType::UInt8},
    {"uint8", ScalarType::UInt8},     {"short", ScalarType::Int16},     {"int16", ScalarType::Int16},
    {"ushort", ScalarType::UInt16},   {"uint16", ScalarType::UInt16},   {"int", ScalarType::Int32},
    {"int32", ScalarType::Int32},     {"uint", ScalarType::UInt32},     {"uint32", ScalarType::UInt32},
    {"float", ScalarType::Float32},   {"float32", ScalarType::Float32}, {"double", ScalarType::Float64},
    {"float64", ScalarType::Float64},
};

std::optional<ScalarType> parseScalarType(std::string_view name) {
    for (const TypeName& entry : kTypeNames) {
        if (entry.name == name) {
            return entry.type;
        }
    }
    return std::nullopt;
}

bool isIntegerType(ScalarType type) { return type != ScalarType::Float32 && type != ScalarType::Float64; }

std::size_t scalarSize(ScalarType type) {
    switch (type) {
    case ScalarType::Int8:
    case ScalarType::UInt8: return 1;
    case ScalarType::Int16:
    case ScalarType::UInt16: return 2;
    case ScalarType::Int32:
    case ScalarType::UInt32:
    case ScalarType::Float32: return 4;
    case ScalarType::Float64: return 8;
    }
    return 0;
}

struct Property {
    std::string name;
    ScalarType type = ScalarType::Float32; // the value type; for a list, of each item
    bool isList = false;
    ScalarType countType = ScalarType::UInt8; // lists only
};

struct Element {
    std::string name;
    uint64_t count = 0;
    std::vector<Property> properties;
};

struct Header {
    Format format = Format::Ascii;
    std::vector<Element> elements;
    std::size_t bodyOffset = 0; // first byte after the end_header line
};

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// Removes and returns the next whitespace-separated token from `rest`.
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

std::string parseHeaderLine(std::string_view line, Header& header, bool& sawFormat, bool& done) {
    const std::string_view keyword = nextToken(line);
    if (keyword == "format") {
        const std::string_view name = nextToken(line);
        const std::string_view version = nextToken(line);
        if (name == "ascii") {
            header.format = Format::Ascii;
        } else if (name == "binary_little_endian") {
            header.format = Format::BinaryLittleEndian;
        } else if (name == "binary_big_endian") {
            header.format = Format::BinaryBigEndian;
        } else {
            return "unknown format '" + std::string(name) + "'";
        }
        if (version != "1.0") {
            return "unsupported PLY version '" + std::string(version) + "'";
        }
        sawFormat = true;
    } else if (keyword == "element") {
        Element element;
        element.name = nextToken(line);
        const std::string_view countText = nextToken(line);
        const auto [ptr, ec] =
            std::from_chars(countText.data(), countText.data() + countText.size(), element.count);
        if (element.name.empty() || countText.empty() || ec != std::errc{} ||
            ptr != countText.data() + countText.size()) {
            return "expected 'element <name> <count>'";
        }
        header.elements.push_back(std::move(element));
    } else if (keyword == "property") {
        if (header.elements.empty()) {
            return "property before any element";
        }
        Property property;
        const std::string_view typeName = nextToken(line);
        if (typeName == "list") {
            const auto countType = parseScalarType(nextToken(line));
            const auto itemType = parseScalarType(nextToken(line));
            if (!countType || !itemType || !isIntegerType(*countType)) {
                return "expected 'property list <integer type> <type> <name>'";
            }
            property.isList = true;
            property.countType = *countType;
            property.type = *itemType;
        } else if (const auto type = parseScalarType(typeName)) {
            property.type = *type;
        } else {
            return "unknown property type '" + std::string(typeName) + "'";
        }
        property.name = nextToken(line);
        if (property.name.empty()) {
            return "property has no name";
        }
        header.elements.back().properties.push_back(std::move(property));
    } else if (keyword == "end_header") {
        if (!sawFormat) {
            return "end_header before any format line";
        }
        done = true;
    } else if (!keyword.empty() && keyword != "comment" && keyword != "obj_info") {
        return "unknown keyword '" + std::string(keyword) + "'";
    }
    return {};
}

std::string parseHeader(std::string_view data, Header& header) {
    std::size_t offset = 0;
    bool sawFormat = false;
    bool done = false;
    for (std::size_t lineNumber = 1; !done; ++lineNumber) {
        const std::size_t newline = data.find('\n', offset);
        if (newline == std::string_view::npos) {
            return lineNumber == 1 ? "not a PLY file" : "header has no end_header line";
        }
        std::string_view line = data.substr(offset, newline - offset);
        offset = newline + 1;

        if (lineNumber == 1) {
            if (nextToken(line) != "ply" || !nextToken(line).empty()) {
                return "not a PLY file (the first line must be 'ply')";
            }
            continue;
        }
        if (std::string error = parseHeaderLine(line, header, sawFormat, done); !error.empty()) {
            return "header line " + std::to_string(lineNumber) + ": " + error;
        }
    }
    header.bodyOffset = offset;
    return {};
}

// ---- Body --------------------------------------------------------------------

// Reads the values of the body one at a time, as text or binary. Every value is
// returned as a double, which holds every PLY scalar type exactly.
class BodyReader {
  public:
    BodyReader(std::string_view body, Format format) : m_rest(body), m_format(format) {}

    // On failure returns false and error() says why.
    bool read(ScalarType type, double& out) {
        return m_format == Format::Ascii ? readText(type, out) : readBinary(type, out);
    }

    const std::string& error() const { return m_error; }
    std::size_t remainingBytes() const { return m_rest.size(); }

    // The fewest bytes one item of `element` can take: binary, the size of each scalar
    // (a list at least its count); text, one character and one separator per value.
    std::size_t minimumRecordBytes(const Element& element) const {
        std::size_t bytes = 0;
        for (const Property& property : element.properties) {
            bytes += m_format == Format::Ascii
                         ? 2
                         : scalarSize(property.isList ? property.countType : property.type);
        }
        return std::max<std::size_t>(bytes, 1);
    }

  private:
    bool readText(ScalarType type, double& out) {
        // Items usually sit one per line, but any whitespace separates values.
        std::size_t begin = 0;
        while (begin < m_rest.size() && (isSpace(m_rest[begin]) || m_rest[begin] == '\n')) {
            ++begin;
        }
        std::size_t end = begin;
        while (end < m_rest.size() && !isSpace(m_rest[end]) && m_rest[end] != '\n') {
            ++end;
        }
        std::string_view token = m_rest.substr(begin, end - begin);
        m_rest.remove_prefix(end);
        if (token.empty()) {
            m_error = "unexpected end of data";
            return false;
        }

        const std::string_view original = token;
        if (token.front() == '+') {
            token.remove_prefix(1); // from_chars-style parsers do not accept a leading '+'
        }
        const char* last = token.data() + token.size();
        bool ok = false;
        if (isIntegerType(type)) {
            int64_t value = 0;
            const auto [ptr, ec] = std::from_chars(token.data(), last, value);
            ok = ec == std::errc{} && ptr == last;
            out = static_cast<double>(value);
        } else if (type == ScalarType::Float32) {
            // Parsed straight to float: going through double could round twice.
            float value = 0.0f;
            const auto [ptr, ec] = fast_float::from_chars(token.data(), last, value);
            ok = ec == std::errc{} && ptr == last;
            out = value;
        } else {
            const auto [ptr, ec] = fast_float::from_chars(token.data(), last, out);
            ok = ec == std::errc{} && ptr == last;
        }
        if (!ok) {
            m_error = "invalid number '" + std::string(original) + "'";
        }
        return ok;
    }

    bool readBinary(ScalarType type, double& out) {
        const std::size_t size = scalarSize(type);
        if (m_rest.size() < size) {
            m_error = "unexpected end of data";
            return false;
        }
        const std::endian order =
            m_format == Format::BinaryLittleEndian ? std::endian::little : std::endian::big;
        const char* bytes = m_rest.data();
        switch (type) {
        case ScalarType::Int8: out = detail::loadScalar<int8_t>(bytes, order); break;
        case ScalarType::UInt8: out = detail::loadScalar<uint8_t>(bytes, order); break;
        case ScalarType::Int16: out = detail::loadScalar<int16_t>(bytes, order); break;
        case ScalarType::UInt16: out = detail::loadScalar<uint16_t>(bytes, order); break;
        case ScalarType::Int32: out = detail::loadScalar<int32_t>(bytes, order); break;
        case ScalarType::UInt32: out = detail::loadScalar<uint32_t>(bytes, order); break;
        case ScalarType::Float32: out = detail::loadScalar<float>(bytes, order); break;
        case ScalarType::Float64: out = detail::loadScalar<double>(bytes, order); break;
        }
        m_rest.remove_prefix(size);
        return true;
    }

    std::string_view m_rest;
    Format m_format;
    std::string m_error;
};

// The values of one element item, indexed like Element::properties. A scalar property
// fills `scalars`; a list property fills `lists` (and leaves its scalar at 0).
struct Item {
    std::vector<double> scalars;
    std::vector<std::vector<double>> lists;
};

std::string itemError(const Element& element, uint64_t index, std::string_view what) {
    return "element '" + element.name + "' item " + std::to_string(index) + ": " + std::string(what);
}

std::string readItem(const Element& element, uint64_t index, BodyReader& reader, Item& item) {
    const std::size_t propertyCount = element.properties.size();
    item.scalars.assign(propertyCount, 0.0);
    item.lists.resize(propertyCount); // keeps each list's capacity across items
    for (std::size_t i = 0; i < propertyCount; ++i) {
        const Property& property = element.properties[i];
        if (!property.isList) {
            if (!reader.read(property.type, item.scalars[i])) {
                return itemError(element, index, reader.error());
            }
            continue;
        }
        double length = 0.0;
        if (!reader.read(property.countType, length)) {
            return itemError(element, index, reader.error());
        }
        if (length < 0.0) {
            return itemError(element, index, "negative list length");
        }
        std::vector<double>& list = item.lists[i];
        list.clear();
        for (double k = 0.0; k < length; k += 1.0) {
            double value = 0.0;
            if (!reader.read(property.type, value)) {
                return itemError(element, index, reader.error());
            }
            list.push_back(value);
        }
    }
    return {};
}

// Index of the scalar property called `name`, if the element has one.
std::optional<std::size_t> findScalar(const Element& element, std::string_view name) {
    for (std::size_t i = 0; i < element.properties.size(); ++i) {
        if (element.properties[i].name == name && !element.properties[i].isList) {
            return i;
        }
    }
    return std::nullopt;
}

std::optional<std::size_t> findList(const Element& element, std::string_view name) {
    for (std::size_t i = 0; i < element.properties.size(); ++i) {
        if (element.properties[i].name == name && element.properties[i].isList) {
            return i;
        }
    }
    return std::nullopt;
}

struct PlyState {
    Mesh& mesh;
    std::vector<Vec2> vertexUvs; // one per vertex, when the vertex element has them
    std::vector<Vec2> cornerUvs; // one per corner, when the face element has `texcoord`
    bool anyCornerUv = false;    // true once a face had a usable `texcoord` list
    std::vector<uint32_t> faceVerts;
    Item item;
};

std::string readVertices(const Element& element, BodyReader& reader, PlyState& state) {
    const auto x = findScalar(element, "x");
    const auto y = findScalar(element, "y");
    const auto z = findScalar(element, "z");
    if (!x || !y || !z) {
        return "the vertex element has no x, y and z properties";
    }
    std::optional<std::size_t> u;
    std::optional<std::size_t> v;
    constexpr std::pair<std::string_view, std::string_view> kUvNames[] = {
        {"s", "t"}, {"u", "v"}, {"texture_u", "texture_v"}, {"texture_s", "texture_t"}};
    for (const auto& [uName, vName] : kUvNames) {
        u = findScalar(element, uName);
        v = findScalar(element, vName);
        if (u && v) {
            break;
        }
    }
    const bool hasUvs = u && v;

    // A lying count must not trigger a huge allocation: reserve no more vertices than
    // the remaining bytes can hold at the smallest possible record size.
    const auto reserve = static_cast<std::size_t>(
        std::min<uint64_t>(element.count, reader.remainingBytes() / reader.minimumRecordBytes(element)));
    state.mesh.positions.reserve(reserve);
    if (hasUvs) {
        state.vertexUvs.reserve(reserve);
    }
    for (uint64_t index = 0; index < element.count; ++index) {
        if (std::string error = readItem(element, index, reader, state.item); !error.empty()) {
            return error;
        }
        const std::vector<double>& values = state.item.scalars;
        const Vec3 position{static_cast<float>(values[*x]), static_cast<float>(values[*y]),
                            static_cast<float>(values[*z])};
        if (!detail::isFinitePosition(position)) {
            return itemError(element, index, detail::kNonFinitePosition);
        }
        state.mesh.positions.push_back(position);
        if (hasUvs) {
            state.vertexUvs.push_back(Vec2{static_cast<float>(values[*u]), static_cast<float>(values[*v])});
        }
    }
    return {};
}

bool toVertexIndex(double value, uint32_t& out) {
    if (!(value >= 0.0 && value <= 4294967295.0 && value == std::floor(value))) {
        return false;
    }
    out = static_cast<uint32_t>(value);
    return true;
}

std::string readFaces(const Element& element, BodyReader& reader, PlyState& state) {
    auto indices = findList(element, "vertex_indices");
    if (!indices) {
        indices = findList(element, "vertex_index");
    }
    if (!indices || !isIntegerType(element.properties[*indices].type)) {
        return "the face element has no integer vertex_indices list";
    }
    const auto texcoords = findList(element, "texcoord");

    for (uint64_t index = 0; index < element.count; ++index) {
        if (std::string error = readItem(element, index, reader, state.item); !error.empty()) {
            return error;
        }
        const std::vector<double>& list = state.item.lists[*indices];
        if (list.size() < 3) {
            return itemError(element, index, "a face needs at least three vertices");
        }
        state.faceVerts.clear();
        for (double value : list) {
            uint32_t vertex = 0;
            if (!toVertexIndex(value, vertex)) {
                return itemError(element, index, "invalid vertex index");
            }
            state.faceVerts.push_back(vertex);
        }
        state.mesh.addFace(state.faceVerts);

        if (texcoords) {
            // Two numbers per corner; faces with anything else get (0, 0) corners.
            const std::vector<double>& uvs = state.item.lists[*texcoords];
            const bool usable = uvs.size() == 2 * list.size();
            state.anyCornerUv = state.anyCornerUv || usable;
            for (std::size_t c = 0; c < list.size(); ++c) {
                state.cornerUvs.push_back(
                    usable ? Vec2{static_cast<float>(uvs[2 * c]), static_cast<float>(uvs[2 * c + 1])}
                           : Vec2{});
            }
        }
    }
    return {};
}

std::string skipElement(const Element& element, BodyReader& reader, PlyState& state) {
    if (element.properties.empty()) {
        return {}; // its items hold no data, however many the header claims
    }
    for (uint64_t index = 0; index < element.count; ++index) {
        if (std::string error = readItem(element, index, reader, state.item); !error.empty()) {
            return error;
        }
    }
    return {};
}

// Checks indices and attaches UVs once every element has been read (a file may list
// its faces before its vertices).
std::string finish(PlyState& state, bool sawVertices) {
    Mesh& mesh = state.mesh;
    if (!sawVertices) {
        return "the file has no vertex element";
    }
    for (uint32_t vertex : mesh.corners) {
        if (vertex >= mesh.positions.size()) {
            return "face vertex index " + std::to_string(vertex) + " is out of range (" +
                   std::to_string(mesh.positions.size()) + " vertices)";
        }
    }
    if (state.anyCornerUv && state.cornerUvs.size() == mesh.corners.size()) {
        mesh.uvs = std::move(state.cornerUvs);
    } else if (!state.vertexUvs.empty() && !mesh.corners.empty()) {
        mesh.uvs.reserve(mesh.corners.size());
        for (uint32_t vertex : mesh.corners) {
            mesh.uvs.push_back(state.vertexUvs[vertex]);
        }
    }
    return {};
}

} // namespace

MeshReadResult readPly(std::string_view data) {
    MeshReadResult result;
    Header header;
    if (std::string error = parseHeader(data, header); !error.empty()) {
        result.error = std::move(error);
        return result;
    }

    BodyReader reader(data.substr(header.bodyOffset), header.format);
    PlyState state{result.mesh, {}, {}, false, {}, {}};
    bool sawVertices = false;
    std::string error;
    for (const Element& element : header.elements) {
        if (element.name == "vertex" && !sawVertices) {
            sawVertices = true;
            error = readVertices(element, reader, state);
        } else if (element.name == "face") {
            error = readFaces(element, reader, state);
        } else {
            error = skipElement(element, reader, state);
        }
        if (!error.empty()) {
            break;
        }
    }
    if (error.empty()) {
        error = finish(state, sawVertices);
    }
    if (!error.empty()) {
        result.error = std::move(error);
        result.mesh = Mesh{};
    }
    return result;
}

MeshReadResult loadPlyFile(const std::filesystem::path& path) {
    std::string data;
    if (std::string error = detail::readWholeFile(path, data); !error.empty()) {
        return MeshReadResult{Mesh{}, std::move(error)};
    }
    return readPly(data);
}

} // namespace cumadh::io
