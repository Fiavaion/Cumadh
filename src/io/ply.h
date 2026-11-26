#pragma once

// Stanford PLY reading (MUDBOX_PARITY §12: import PLY). Our own code.
//
// Supported: the `ascii`, `binary_little_endian` and `binary_big_endian` formats, every
// PLY scalar type under both its old (`uchar`) and sized (`uint8`) names, and any number
// of elements and properties in any order.
//   - `vertex` element: `x`, `y`, `z` (any scalar type; doubles are rounded to float).
//     Per-vertex texture coordinates are kept (as per-corner UVs) when a pair named
//     `s`/`t`, `u`/`v`, `texture_u`/`texture_v` or `texture_s`/`texture_t` is present.
//   - `face` element: a list named `vertex_indices` (or `vertex_index`) with any integer
//     count and index types. A per-face `texcoord` list with two numbers per corner
//     (as MeshLab writes) takes precedence over per-vertex texture coordinates.
//   - Every other element and property (normals, colours, edges, materials) is read
//     past and ignored.

#include "io/mesh_read_result.h"

#include <filesystem>
#include <string_view>

namespace cumadh::io {

// Parses PLY file contents (text or binary). On failure the mesh is empty and the
// error says what was wrong: a header line number, or the element and item for data.
// The returned mesh has no adjacency; call rebuildAdjacency() if needed.
MeshReadResult readPly(std::string_view data);

// Reads and parses a file. Errors include I/O failures.
MeshReadResult loadPlyFile(const std::filesystem::path& path);

} // namespace cumadh::io
