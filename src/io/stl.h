#pragma once

// STL reading, ASCII and binary (MUDBOX_PARITY §12: import STL). Our own code.
//
// STL stores every triangle with its own three corner positions and no sharing, so the
// reader welds corners whose positions are exactly equal (bit for bit, except that +0
// and -0 count as equal) into one vertex. A closed cube comes back with 8 vertices and
// 12 triangles. No tolerance is applied: nearly-equal positions stay separate.
// Facet normals and the binary per-triangle attribute word are ignored.
//
// Binary or ASCII: a file whose size is exactly 84 + 50 * (triangle count at byte 80)
// is binary, even when it begins with "solid" (many exporters write that into the
// binary header). Otherwise a file that begins with "solid" is ASCII, and anything
// else is binary.

#include "io/mesh_read_result.h"

#include <filesystem>
#include <string_view>

namespace cumadh::io {

// Parses STL file contents. A file with no triangles is an error. The returned mesh has
// no adjacency; call rebuildAdjacency() if needed.
MeshReadResult readStl(std::string_view data);

// Reads and parses a file. Errors include I/O failures.
MeshReadResult loadStlFile(const std::filesystem::path& path);

} // namespace cumadh::io
