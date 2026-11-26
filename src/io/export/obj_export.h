#pragma once

// OBJ export with a material library (MUDBOX_PARITY §12 "Export: OBJ (per level)"; PRD M4
// "Export OBJ/FBX with maps").
//
// `<name>.obj` holds every mesh as an `o` group with its positions, one `vt` per face
// corner and its faces; `<name>.mtl` beside it holds the materials:
//   Kd, Ks         diffuse and specular colours (linear, as Cumadh keeps them)
//   Ns             1000 x gloss^2 (Blender reads roughness = 1 - sqrt(Ns / 1000))
//   map_Kd         diffuse            map_Ks   specular        map_Ns   gloss
//   norm, map_Bump normal map (map_Bump is where Blender and most viewers look for it)
//   bump           bump (height) map, written only when there is no normal map: the two
//                  keys are one slot in most readers, and the normal map wins
//   disp           displacement        refl     reflection      map_Ke   emissive
//   map_d          opacity
// Map paths are relative to the OBJ where the map lies in its folder (export_types.h).
// Floats are written in their shortest round-tripping form, as io/obj.h writes them.
// Both files go to "<path>.tmp" first and are renamed once complete.

#include "io/export/export_types.h"

#include <filesystem>
#include <string>

namespace cumadh::io {

// Writes `path` (.obj) and the .mtl of the same name beside it (only when the scene has
// materials). Returns an error message, empty on success.
std::string writeObjScene(const std::filesystem::path& path, const ExportScene& scene);

// The material library alone, as text (for the tests).
std::string mtlText(const ExportScene& scene, const std::filesystem::path& folder);

} // namespace cumadh::io
