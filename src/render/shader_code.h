#pragma once

// SPIR-V for the renderer's shaders. The GLSL sources live in shaders/; the build
// compiles them with glslc and embeds the words in the binary (shader_code.cpp), so
// no shader files need to be found at run time.

#include <cstdint>
#include <span>

namespace cumadh::render::shaders {

std::span<const uint32_t> meshVert();
std::span<const uint32_t> meshFrag();
std::span<const uint32_t> wireframeVert();
std::span<const uint32_t> wireframeFrag();
std::span<const uint32_t> gridVert();
std::span<const uint32_t> gridFrag();
std::span<const uint32_t> brushCursorVert();
std::span<const uint32_t> brushCursorFrag();
std::span<const uint32_t> stencilOverlayVert();
std::span<const uint32_t> stencilOverlayFrag();
std::span<const uint32_t> pbrVert(); // lit shading, meshes without UVs
std::span<const uint32_t> pbrFrag();
std::span<const uint32_t> pbrUvVert(); // lit shading, meshes with UVs (CUMADH_UV)
std::span<const uint32_t> pbrUvFrag();
// GPU texture painting (ADR-023): a paint pass, composite tiles, display blocks and the
// display's levels above the blocks.
std::span<const uint32_t> paintDabComp();
std::span<const uint32_t> paintCompositeComp();
std::span<const uint32_t> paintDisplayComp();
std::span<const uint32_t> paintPyramidComp();
// The viewport filters (ADR-035): ambient occlusion and cavity from depth and normals, and
// their composite (a full-screen triangle).
std::span<const uint32_t> viewportFiltersComp();
std::span<const uint32_t> viewportFiltersVert();
std::span<const uint32_t> viewportFiltersFrag();
// A filtered frame's surfaces (CUMADH_NORMALS): as meshFrag, gridFrag, pbrFrag and pbrUvFrag,
// also writing the view-space normal to a second colour attachment.
std::span<const uint32_t> meshNormalsFrag();
std::span<const uint32_t> gridNormalsFrag();
std::span<const uint32_t> pbrNormalsFrag();
std::span<const uint32_t> pbrUvNormalsFrag();

} // namespace cumadh::render::shaders
