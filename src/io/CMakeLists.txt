# cre_io: file formats. Qt- and Vulkan-free so headless tools and tests can use it.
add_library(cre_io STATIC
  import.h
  import.cpp
  obj.h
  obj.cpp)

target_link_libraries(cre_io PUBLIC cre_core PRIVATE FastFloat::fast_float)
cre_set_warnings(cre_io)
