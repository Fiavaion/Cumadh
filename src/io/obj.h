#pragma once

// Wavefront OBJ reading and writing. The format handling is our own code; number text
// is parsed with fast_float and written with std::to_chars.
//
// Supported on read: `v x y z` optionally followed by w or by an r g b vertex colour
// (both ignored), `vt u [v [w]]`, and `f` with any of the forms `v`, `v/t`, `v//n`,
// `v/t/n`, including negative (relative) indices. A leading UTF-8 byte-order mark and
// `#` comments (whole-line or trailing) are skipped. Normals (`vn`), groups, objects,
// materials, smoothing groups, lines and points are skipped too: M1 recomputes normals
// and later milestones add the rest. Line continuations (`\`) are not supported.
//
// Written floats use the shortest text that parses back to the identical float, so for
// every finite value (including subnormals and -0) a write followed by a read reproduces
// the bits exactly. Infinities round-trip as values; NaN payload bits do not.

#include "core/mesh/mesh.h"

#include <filesystem>
#include <string>
#include <string_view>

namespace cre::io {

struct ObjReadResult {
    Mesh mesh;
    std::string error; // empty on success; otherwise "line N: what went wrong"

    bool ok() const { return error.empty(); }
};

// Parses OBJ text. The returned mesh has no adjacency; call rebuildAdjacency() if needed.
ObjReadResult readObj(std::string_view text);

// Reads and parses a file. Errors include I/O failures.
ObjReadResult loadObjFile(const std::filesystem::path& path);

// Formats `mesh` as OBJ text. If the mesh has UVs there is one `vt` per corner.
// Precondition: mesh.uvs is empty or has exactly one entry per corner.
std::string writeObj(const Mesh& mesh);

// Writes writeObj(mesh) to `path` via a temporary file ("<path>.tmp") that is renamed
// over the target, so an existing file is never left half-written. Returns false and
// fills `error` on failure.
bool saveObjFile(const std::filesystem::path& path, const Mesh& mesh, std::string& error);

} // namespace cre::io
