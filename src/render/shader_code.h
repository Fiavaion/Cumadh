#pragma once

// SPIR-V for the renderer's shaders. The GLSL sources live in shaders/; the build
// compiles them with glslc and embeds the words in the binary (shader_code.cpp), so
// no shader files need to be found at run time.

#include <cstdint>
#include <span>

namespace cre::render::shaders {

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
std::span<const uint32_t> pbrUvVert(); // lit shading, meshes with UVs (CRE_UV)
std::span<const uint32_t> pbrUvFrag();

} // namespace cre::render::shaders
