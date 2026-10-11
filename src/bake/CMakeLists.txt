# cre_bake: map extraction (ARCHITECTURE §1 engines, PRD M4, MUDBOX_PARITY §6): the target
# surface and its MikkTSpace frames, UV rasterisation per UDIM tile, the correspondence
# with the source (subdivision or ray casting), the map values (normal, displacement,
# vector displacement, AO, cavity) and the job that bakes them into float buffers; and the
# inverse, a (vector) displacement map applied to a level as a sculpt layer. Must
# never link Qt or Vulkan (PRD D4); the top-level CMakeLists.txt checks it.
add_library(cre_bake STATIC
  baked_tile.h
  baked_tile.cpp
  bake_maps.h
  bake_maps.cpp
  correspondence.h
  correspondence.cpp
  displacement_layer.h
  displacement_layer.cpp
  occlusion.h
  occlusion.cpp
  tangent_space.h
  tangent_space.cpp
  target_surface.h
  target_surface.cpp
  uv_raster.h
  uv_raster.cpp
  vector_displacement.h
  vector_displacement.cpp)

target_link_libraries(cre_bake PUBLIC cre_core PRIVATE mikktspace::mikktspace)
target_compile_features(cre_bake PUBLIC cxx_std_20)
cre_set_warnings(cre_bake)
cre_set_deterministic_fp(cre_bake)
