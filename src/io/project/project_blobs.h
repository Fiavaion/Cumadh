#pragma once

// The binary entries of a .cumadh project (ARCHITECTURE §8, ADR-020): a level's base mesh,
// offsets (base detail and sculpt layers) and freeze masks. Each is self-describing and
// versioned on its own, so a later format can add a kind or a version of one without
// touching the others (PRD D11: readers accept every older version forever).
//
// Every blob starts with a 16-byte header:
//   bytes 0-3   "CMDB" (read: also "CREB", written before the rename from Cré, ADR-033)
//   bytes 4-7   the kind: "MESH", "OFFS" or "MASK"
//   bytes 8-11  the kind's version (uint32, 1 for all three in format v1)
//   bytes 12-15 zero (reserved)
// then its payload. Every number is little-endian; floats are IEEE 754 binary32, stored
// as their bits, so a round trip keeps every bit (-0.0, subnormals; NaN is refused where
// a position or mask holds one).
//
// MESH v1: uint32 vertexCount, faceCount, cornerCount, flags (bit 0: UVs present; other
//   bits zero); vertexCount x (x, y, z) float; faceCount x (firstCorner, cornerCount)
//   uint32; cornerCount x uint32 vertex index; with UVs, cornerCount x (u, v) float.
//   Read back as the same Mesh field by field (no adjacency; freeze travels as MASK).
// OFFS v1: uint32 vertexCount, blockCount, then blockCount blocks of 64 consecutive
//   vertices (ADR-013's SparseOffsets blocks), each a uint32 block index (strictly
//   ascending) and 64 x (x, y, z) float; entries past vertexCount are zero. A block is
//   written when any of its values has a bit set; a missing block is all +0.0.
// MASK v1: uint32 count, then count floats in [0, 1].
// GUID v1 (an object's guide curves, ADR-026; optional, so files without it read as before):
//   uint32 base topology hash, low then high half (core/multires/guide_curves.h); uint32
//   curveCount, pointCount; curveCount x uint32 points per curve (each at least 2, summing to
//   pointCount); pointCount x (uint32 base face, uint32 corner, float s, float t), s and t in
//   [0, 1]. Faces are checked against the base by the reader, which knows it.

#include "core/math/vec.h"
#include "core/mesh/mesh.h"
#include "core/multires/guide_curves.h"
#include "core/multires/sculpt_layers.h"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace cumadh::io {

std::vector<uint8_t> encodeMeshBlob(const Mesh& mesh);
// The mesh, or nothing (with `error`) for a blob that is not a valid MESH v1: wrong
// header, sizes that disagree with the counts, a face outside the corners, fewer than
// three corners, a corner naming a missing vertex, or a position that is not finite.
std::optional<Mesh> decodeMeshBlob(std::span<const uint8_t> blob, std::string& error);

std::vector<uint8_t> encodeOffsetsBlob(std::span<const Vec3> offsets);
std::vector<uint8_t> encodeOffsetsBlob(const SparseOffsets& offsets);
// Dense (the base detail): exactly `vertexCount` values.
std::optional<std::vector<Vec3>> decodeOffsetsDense(std::span<const uint8_t> blob, std::size_t vertexCount,
                                                    std::string& error);
// Sparse (a sculpt layer): the stored blocks allocated, every other vertex unwritten.
std::optional<SparseOffsets> decodeOffsetsSparse(std::span<const uint8_t> blob, std::size_t vertexCount,
                                                 std::string& error);

std::vector<uint8_t> encodeMaskBlob(std::span<const float> mask);
// Exactly `count` values, each in [0, 1].
std::optional<std::vector<float>> decodeMaskBlob(std::span<const uint8_t> blob, std::size_t count,
                                                 std::string& error);

// A blob's whole size from its first bytes, so the reader allocates only what the counts
// call for and refuses an archive that records another size (M4 review F1). Each needs
// at least the given head (`k...HeadBytes`); nothing (with `error`) for a head that is
// not of its kind or version, or (offsets) whose counts disagree with `vertexCount`.
inline constexpr std::size_t kMeshHeadBytes = 32;
inline constexpr std::size_t kOffsetsHeadBytes = 24;
std::optional<uint64_t> meshBlobBytes(std::span<const uint8_t> head, std::string& error);
std::optional<uint64_t> offsetsBlobBytes(std::span<const uint8_t> head, std::size_t vertexCount,
                                         std::string& error);
uint64_t maskBlobBytes(std::size_t count);

std::vector<uint8_t> encodeGuidesBlob(const GuideCurves& guides);
// Exactly `curves` curves of `points` points in all (the manifest's counts), each point in
// its face's [0, 1] square; nothing (with `error`) otherwise. guidesBlobBytes: its size.
inline constexpr std::size_t kGuidesHeadBytes = 32;
uint64_t guidesBlobBytes(uint64_t curves, uint64_t points);
std::optional<GuideCurves> decodeGuidesBlob(std::span<const uint8_t> blob, uint64_t curves, uint64_t points,
                                            std::string& error);

// FNV-1a over the bits of the positions, as 16 hex digits: what a level's rebuilt final
// positions are checked against on load.
std::string positionsHash(std::span<const Vec3> positions);

} // namespace cumadh::io
