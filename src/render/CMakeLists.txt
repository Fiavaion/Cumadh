# cre_render: the viewport renderer (ARCHITECTURE §6). Qt-free; draws through cre_gpu.

# Shaders: GLSL in shaders/ -> SPIR-V at build time, with glslc from vcpkg's `shaderc`
# (a host tool, so it is the build machine's glslc even when cross-compiling). The
# SPIR-V is written as C initialiser lists (-mfmt=c) and compiled into the binary by
# shader_code.cpp.
find_program(CRE_GLSLC glslc
  PATHS "${VCPKG_INSTALLED_DIR}/${VCPKG_HOST_TRIPLET}/tools/shaderc"
  NO_DEFAULT_PATH
  REQUIRED)

set(shader_dir "${PROJECT_SOURCE_DIR}/shaders")
set(shader_output_dir "${CMAKE_CURRENT_BINARY_DIR}/shaders")
set(shader_outputs "")
foreach(shader IN ITEMS mesh.vert mesh.frag wireframe.vert wireframe.frag grid.vert grid.frag
                        brush_cursor.vert brush_cursor.frag stencil_overlay.vert stencil_overlay.frag
                        pbr.vert pbr.frag)
  set(output "${shader_output_dir}/${shader}.spv.inc")
  add_custom_command(
    OUTPUT "${output}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_output_dir}"
    COMMAND "${CRE_GLSLC}" --target-env=vulkan1.3 -O -Werror -mfmt=c -o "${output}" "${shader_dir}/${shader}"
    MAIN_DEPENDENCY "${shader_dir}/${shader}"
    COMMENT "glslc ${shader}"
    VERBATIM)
  list(APPEND shader_outputs "${output}")
endforeach()
# The lit shaders again with CRE_UV: the variant for meshes with UVs (textures, bump and
# normal maps; render/pbr_pass.h).
foreach(shader IN ITEMS pbr.vert pbr.frag)
  set(output "${shader_output_dir}/uv_${shader}.spv.inc")
  add_custom_command(
    OUTPUT "${output}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${shader_output_dir}"
    COMMAND "${CRE_GLSLC}" --target-env=vulkan1.3 -O -Werror -DCRE_UV=1 -mfmt=c -o "${output}"
            "${shader_dir}/${shader}"
    MAIN_DEPENDENCY "${shader_dir}/${shader}"
    COMMENT "glslc ${shader} (CRE_UV)"
    VERBATIM)
  list(APPEND shader_outputs "${output}")
endforeach()

add_library(cre_render STATIC
  display_vertices.h
  display_vertices.cpp
  gpu_mesh.h
  gpu_mesh.cpp
  half.h
  ibl.h
  ibl.cpp
  live_texture.h
  live_texture.cpp
  matcap.h
  matcap.cpp
  pbr_pass.h
  pbr_pass.cpp
  texture_data.h
  texture_data.cpp
  renderer.h
  renderer.cpp
  offscreen_frames.h
  offscreen_frames.cpp
  shader_code.h
  shader_code.cpp
  stencil_overlay.h
  stencil_overlay.cpp
  ${shader_outputs})

target_include_directories(cre_render PRIVATE "${shader_output_dir}")
target_link_libraries(cre_render PUBLIC cre_core cre_gpu)
target_compile_definitions(cre_render PRIVATE VK_NO_PROTOTYPES)
cre_set_warnings(cre_render)
