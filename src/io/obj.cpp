#include "io/obj.h"

#include <fast_float/fast_float.h>

#include <charconv>
#include <cstdint>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace cre::io {
namespace {

// ---- Tokenising --------------------------------------------------------------

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r'; }

// Removes and returns the next whitespace-separated token from `rest`.
// Returns an empty view when `rest` holds no more tokens.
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

// ---- Number parsing ----------------------------------------------------------

// Parses the whole of `token` as a float, correctly rounded (subnormals included) and
// independent of the process locale, which matters because Qt switches the C locale to
// the user's (where "," may be the decimal separator). fast_float is used on every
// platform because Apple's libc++ has no floating-point std::from_chars.
bool parseFloat(std::string_view token, float& out) {
    if (!token.empty() && token.front() == '+') {
        token.remove_prefix(1); // from_chars-style parsers do not accept a leading '+'
    }
    if (token.empty()) {
        return false;
    }
    const char* end = token.data() + token.size();
    const auto [ptr, ec] = fast_float::from_chars(token.data(), end, out);
    return ec == std::errc{} && ptr == end;
}

// Parses every remaining token in `rest` as a number. Returns how many there were, or
// -1 if any of them is not a number.
int countNumbers(std::string_view rest) {
    int count = 0;
    float ignored = 0.0f;
    for (std::string_view token = nextToken(rest); !token.empty(); token = nextToken(rest)) {
        if (!parseFloat(token, ignored)) {
            return -1;
        }
        ++count;
    }
    return count;
}

bool parseInt(std::string_view token, int64_t& out) {
    if (token.empty()) {
        return false;
    }
    const char* end = token.data() + token.size();
    const auto [ptr, ec] = std::from_chars(token.data(), end, out);
    return ec == std::errc{} && ptr == end;
}

// Converts a 1-based (or negative, relative-to-end) OBJ index to a 0-based index.
// Returns false if the index is 0 or refers outside [0, count).
bool resolveIndex(int64_t objIndex, std::size_t count, uint32_t& out) {
    const int64_t size = static_cast<int64_t>(count);
    const int64_t zeroBased = objIndex > 0 ? objIndex - 1 : size + objIndex;
    if (objIndex == 0 || zeroBased < 0 || zeroBased >= size) {
        return false;
    }
    out = static_cast<uint32_t>(zeroBased);
    return true;
}

// ---- Line handlers -----------------------------------------------------------

struct ParseState {
    Mesh& mesh;
    std::vector<Vec2> texcoords; // `vt` entries, referenced by faces
    std::vector<uint32_t> faceVerts;
    std::vector<Vec2> faceUvs;
};

std::string parseVertex(std::string_view rest, ParseState& state) {
    Vec3 p;
    if (!parseFloat(nextToken(rest), p.x) || !parseFloat(nextToken(rest), p.y) ||
        !parseFloat(nextToken(rest), p.z)) {
        return "expected three numbers after 'v'";
    }
    // Accepted extras: a w component (1 number) or an RGB vertex colour (3 numbers).
    // Both are ignored. Anything else is an error rather than silently dropped.
    const int extras = countNumbers(rest);
    if (extras != 0 && extras != 1 && extras != 3) {
        return "'v' takes x y z, optionally followed by w or by r g b";
    }
    state.mesh.positions.push_back(p);
    return {};
}

std::string parseTexcoord(std::string_view rest, ParseState& state) {
    Vec2 uv;
    if (!parseFloat(nextToken(rest), uv.x)) {
        return "expected a number after 'vt'";
    }
    // v is optional in the spec (1D textures; missing means 0), and a 3D w is ignored.
    const std::string_view vToken = nextToken(rest);
    if (!vToken.empty() && !parseFloat(vToken, uv.y)) {
        return "invalid v coordinate in 'vt'";
    }
    const int extras = countNumbers(rest);
    if (extras != 0 && extras != 1) {
        return "'vt' takes u, optionally followed by v and w";
    }
    state.texcoords.push_back(uv);
    return {};
}

std::string parseFace(std::string_view rest, ParseState& state) {
    Mesh& mesh = state.mesh;
    state.faceVerts.clear();
    state.faceUvs.clear();
    bool faceHasUv = false;

    for (std::string_view token = nextToken(rest); !token.empty(); token = nextToken(rest)) {
        // token is "v", "v/t", "v//n" or "v/t/n"; normals are ignored.
        const std::size_t slash = token.find('/');
        const std::string_view vertexPart = token.substr(0, slash);
        std::string_view uvPart;
        if (slash != std::string_view::npos) {
            const std::string_view afterSlash = token.substr(slash + 1);
            uvPart = afterSlash.substr(0, afterSlash.find('/'));
        }

        int64_t objIndex = 0;
        uint32_t vertex = 0;
        if (!parseInt(vertexPart, objIndex) || !resolveIndex(objIndex, mesh.positions.size(), vertex)) {
            return "invalid vertex index '" + std::string(token) + "'";
        }
        state.faceVerts.push_back(vertex);

        uint32_t uvIndex = 0;
        if (uvPart.empty()) {
            state.faceUvs.push_back(Vec2{});
        } else if (parseInt(uvPart, objIndex) && resolveIndex(objIndex, state.texcoords.size(), uvIndex)) {
            state.faceUvs.push_back(state.texcoords[uvIndex]);
            faceHasUv = true;
        } else {
            return "invalid texture coordinate index '" + std::string(token) + "'";
        }
    }

    if (state.faceVerts.size() < 3) {
        return "a face needs at least three vertices";
    }

    // UVs are stored per corner for every face once any face has them; corners of
    // faces without UVs get (0, 0). The first face with UVs pads the earlier corners.
    const bool storeUvs = faceHasUv || !mesh.uvs.empty();
    if (storeUvs) {
        mesh.uvs.resize(mesh.corners.size());
    }
    mesh.addFace(state.faceVerts);
    if (storeUvs) {
        mesh.uvs.insert(mesh.uvs.end(), state.faceUvs.begin(), state.faceUvs.end());
    }
    return {};
}

// ---- Writing -----------------------------------------------------------------

void appendFloat(std::string& out, float value) {
    char buffer[32];
    // No format argument: the shortest representation that round-trips exactly.
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
    out.append(buffer, result.ptr);
}

void appendIndex(std::string& out, std::size_t zeroBasedIndex) {
    char buffer[24];
    const auto result = std::to_chars(buffer, buffer + sizeof(buffer), zeroBasedIndex + 1);
    out.append(buffer, result.ptr);
}

// Paths in error messages are shown as UTF-8. path::string() would use the Windows
// code page and can throw for characters outside it.
std::string displayPath(const std::filesystem::path& path) {
    const std::u8string utf8 = path.generic_u8string();
    return std::string(utf8.begin(), utf8.end());
}

} // namespace

ObjReadResult readObj(std::string_view text) {
    ObjReadResult result;
    ParseState state{result.mesh, {}, {}, {}};

    // Some editors on Windows start UTF-8 files with a byte-order mark.
    constexpr std::string_view kUtf8Bom = "\xEF\xBB\xBF";
    if (text.starts_with(kUtf8Bom)) {
        text.remove_prefix(kUtf8Bom.size());
    }

    std::size_t lineNumber = 0;
    while (!text.empty()) {
        const std::size_t newline = text.find('\n');
        std::string_view line = text.substr(0, newline);
        text.remove_prefix(newline == std::string_view::npos ? text.size() : newline + 1);
        ++lineNumber;

        // '#' starts a comment anywhere on a line, e.g. "v 1 2 3 # tip of the nose".
        line = line.substr(0, line.find('#'));

        const std::string_view keyword = nextToken(line);
        std::string error;
        if (keyword == "v") {
            error = parseVertex(line, state);
        } else if (keyword == "vt") {
            error = parseTexcoord(line, state);
        } else if (keyword == "f") {
            error = parseFace(line, state);
        }
        // Anything else (comments, vn, o, g, s, usemtl, mtllib, l, p) is skipped.

        if (!error.empty()) {
            result.error = "line " + std::to_string(lineNumber) + ": " + error;
            result.mesh = Mesh{};
            return result;
        }
    }
    return result;
}

ObjReadResult loadObjFile(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return ObjReadResult{Mesh{}, "cannot open " + displayPath(path)};
    }
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    if (ec) {
        return ObjReadResult{Mesh{}, "cannot read size of " + displayPath(path) + ": " + ec.message()};
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    if (!file.read(text.data(), static_cast<std::streamsize>(size))) {
        return ObjReadResult{Mesh{}, "cannot read " + displayPath(path)};
    }
    return readObj(text);
}

std::string writeObj(const Mesh& mesh) {
    const bool hasUvs = !mesh.uvs.empty();
    if (hasUvs && mesh.uvs.size() != mesh.corners.size()) {
        throw std::invalid_argument("writeObj: mesh.uvs must be empty or have one entry per corner");
    }

    std::string out;
    out.reserve(mesh.positions.size() * 40 + mesh.corners.size() * (hasUvs ? 40 : 10));
    out += "# Written by Cre\n";

    for (const Vec3& p : mesh.positions) {
        out += "v ";
        appendFloat(out, p.x);
        out += ' ';
        appendFloat(out, p.y);
        out += ' ';
        appendFloat(out, p.z);
        out += '\n';
    }
    for (const Vec2& uv : mesh.uvs) {
        out += "vt ";
        appendFloat(out, uv.x);
        out += ' ';
        appendFloat(out, uv.y);
        out += '\n';
    }
    for (const Face& face : mesh.faces) {
        out += 'f';
        for (uint32_t i = 0; i < face.cornerCount; ++i) {
            const uint32_t corner = face.firstCorner + i;
            out += ' ';
            appendIndex(out, mesh.corners[corner]);
            if (hasUvs) {
                out += '/';
                appendIndex(out, corner); // one vt was written per corner, in order
            }
        }
        out += '\n';
    }
    return out;
}

bool saveObjFile(const std::filesystem::path& path, const Mesh& mesh, std::string& error) {
    const std::string text = writeObj(mesh);

    // Write next to the target, then rename over it: a failed or interrupted save
    // leaves any existing file untouched instead of half-written.
    std::filesystem::path tempPath = path;
    tempPath += ".tmp";
    {
        std::ofstream file(tempPath, std::ios::binary | std::ios::trunc);
        if (!file) {
            error = "cannot open " + displayPath(tempPath) + " for writing";
            return false;
        }
        file.write(text.data(), static_cast<std::streamsize>(text.size()));
        file.close();
        if (!file) {
            error = "cannot write " + displayPath(tempPath);
            std::error_code ignored;
            std::filesystem::remove(tempPath, ignored);
            return false;
        }
    }

    std::error_code ec;
    std::filesystem::rename(tempPath, path, ec); // replaces an existing file
    if (ec) {
        error = "cannot replace " + displayPath(path) + ": " + ec.message();
        std::error_code ignored;
        std::filesystem::remove(tempPath, ignored);
        return false;
    }
    return true;
}

} // namespace cre::io
