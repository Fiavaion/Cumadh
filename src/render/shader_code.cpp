#include "render/shader_code.h"

// Each .spv.inc file is written by `glslc -mfmt=c` at build time (render/CMakeLists.txt):
// a brace-enclosed list of the SPIR-V words, e.g. {0x07230203, 0x00010600, ...}.

namespace cumadh::render::shaders {
namespace {

// clang-format off
constexpr uint32_t kMeshVert[] =
#include "mesh.vert.spv.inc"
;
constexpr uint32_t kMeshFrag[] =
#include "mesh.frag.spv.inc"
;
constexpr uint32_t kWireframeVert[] =
#include "wireframe.vert.spv.inc"
;
constexpr uint32_t kWireframeFrag[] =
#include "wireframe.frag.spv.inc"
;
constexpr uint32_t kGridVert[] =
#include "grid.vert.spv.inc"
;
constexpr uint32_t kGridFrag[] =
#include "grid.frag.spv.inc"
;
constexpr uint32_t kBrushCursorVert[] =
#include "brush_cursor.vert.spv.inc"
;
constexpr uint32_t kBrushCursorFrag[] =
#include "brush_cursor.frag.spv.inc"
;
constexpr uint32_t kStencilOverlayVert[] =
#include "stencil_overlay.vert.spv.inc"
;
constexpr uint32_t kStencilOverlayFrag[] =
#include "stencil_overlay.frag.spv.inc"
;
constexpr uint32_t kPbrVert[] =
#include "pbr.vert.spv.inc"
;
constexpr uint32_t kPbrFrag[] =
#include "pbr.frag.spv.inc"
;
constexpr uint32_t kPbrUvVert[] =
#include "uv_pbr.vert.spv.inc"
;
constexpr uint32_t kPbrUvFrag[] =
#include "uv_pbr.frag.spv.inc"
;
constexpr uint32_t kPaintDabComp[] =
#include "paint_dab.comp.spv.inc"
;
constexpr uint32_t kPaintCompositeComp[] =
#include "paint_composite.comp.spv.inc"
;
constexpr uint32_t kPaintDisplayComp[] =
#include "paint_display.comp.spv.inc"
;
constexpr uint32_t kPaintPyramidComp[] =
#include "paint_pyramid.comp.spv.inc"
;
constexpr uint32_t kViewportFiltersComp[] =
#include "viewport_filters.comp.spv.inc"
;
constexpr uint32_t kViewportFiltersVert[] =
#include "viewport_filters.vert.spv.inc"
;
constexpr uint32_t kViewportFiltersFrag[] =
#include "viewport_filters.frag.spv.inc"
;
constexpr uint32_t kNormalsMeshFrag[] =
#include "normals_mesh.frag.spv.inc"
;
constexpr uint32_t kNormalsGridFrag[] =
#include "normals_grid.frag.spv.inc"
;
constexpr uint32_t kNormalsPbrFrag[] =
#include "normals_pbr.frag.spv.inc"
;
constexpr uint32_t kNormalsPbrUvFrag[] =
#include "normals_uv_pbr.frag.spv.inc"
;
// clang-format on

} // namespace

std::span<const uint32_t> meshVert() { return kMeshVert; }
std::span<const uint32_t> meshFrag() { return kMeshFrag; }
std::span<const uint32_t> wireframeVert() { return kWireframeVert; }
std::span<const uint32_t> wireframeFrag() { return kWireframeFrag; }
std::span<const uint32_t> gridVert() { return kGridVert; }
std::span<const uint32_t> gridFrag() { return kGridFrag; }
std::span<const uint32_t> brushCursorVert() { return kBrushCursorVert; }
std::span<const uint32_t> brushCursorFrag() { return kBrushCursorFrag; }
std::span<const uint32_t> stencilOverlayVert() { return kStencilOverlayVert; }
std::span<const uint32_t> stencilOverlayFrag() { return kStencilOverlayFrag; }
std::span<const uint32_t> pbrVert() { return kPbrVert; }
std::span<const uint32_t> pbrFrag() { return kPbrFrag; }
std::span<const uint32_t> pbrUvVert() { return kPbrUvVert; }
std::span<const uint32_t> pbrUvFrag() { return kPbrUvFrag; }
std::span<const uint32_t> paintDabComp() { return kPaintDabComp; }
std::span<const uint32_t> paintCompositeComp() { return kPaintCompositeComp; }
std::span<const uint32_t> paintDisplayComp() { return kPaintDisplayComp; }
std::span<const uint32_t> paintPyramidComp() { return kPaintPyramidComp; }
std::span<const uint32_t> viewportFiltersComp() { return kViewportFiltersComp; }
std::span<const uint32_t> viewportFiltersVert() { return kViewportFiltersVert; }
std::span<const uint32_t> viewportFiltersFrag() { return kViewportFiltersFrag; }
std::span<const uint32_t> meshNormalsFrag() { return kNormalsMeshFrag; }
std::span<const uint32_t> gridNormalsFrag() { return kNormalsGridFrag; }
std::span<const uint32_t> pbrNormalsFrag() { return kNormalsPbrFrag; }
std::span<const uint32_t> pbrUvNormalsFrag() { return kNormalsPbrUvFrag; }

} // namespace cumadh::render::shaders
