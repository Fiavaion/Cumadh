#pragma once

// FBX export (MUDBOX_PARITY §12 "Export: ... FBX (with materials + map references)";
// PRD M4 "Export OBJ/FBX with maps"; ADR-021).
//
// Cumadh's own writer of binary FBX 7.4 (version 7400), the variant every current reader
// takes (Blender reads no ASCII FBX). It writes what a sculpt hand-off needs and nothing
// else: per mesh a Geometry (positions as doubles, polygons as they are, UVs per corner
// in one layer, one material for all faces), a Model at the origin under the root, a
// Phong Material with its colours, and per texture map a Texture and its Video (file
// name absolute, relative name beside it), connected to the material property Maya and
// Blender read (DiffuseColor, SpecularColor, ShininessExponent, Bump, NormalMap,
// ReflectionFactor, EmissiveColor, TransparentColor, DisplacementColor). Y up, right-
// handed, unit scale 1 (Cumadh's units as FBX centimetres), no normals (readers compute
// them), no animation. Arrays are stored uncompressed (encoding 0, which every reader
// accepts). The header, file id, creation time and footer are the fixed values readers
// expect of a file written at the epoch, so the output is deterministic.
//
// Writes go to "<path>.tmp", renamed over `path` once complete.

#include "io/export/export_types.h"

#include <filesystem>
#include <string>

namespace cumadh::io {

// Returns an error message, empty on success.
std::string writeFbxScene(const std::filesystem::path& path, const ExportScene& scene);

} // namespace cumadh::io
