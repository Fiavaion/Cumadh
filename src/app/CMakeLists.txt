# cre: the Qt application. The only layer (with render/ and gpu/ from M1) allowed to use
# Qt and Vulkan. Vulkan is reached through Qt's QVulkanInstance/QVulkanWindow, which load
# the Vulkan loader at run time, so only the Vulkan headers are linked (from vcpkg).
add_executable(cre
  main.cpp
  main_window.h
  main_window.cpp
  smoke_test.h
  smoke_test.cpp
  viewport/vulkan_viewport.h
  viewport/vulkan_viewport.cpp)

set_target_properties(cre PROPERTIES
  AUTOMOC ON
  WIN32_EXECUTABLE ON) # no console window on Windows; smoke output still reaches pipes

target_compile_definitions(cre PRIVATE CRE_VERSION="${PROJECT_VERSION}")
target_link_libraries(cre PRIVATE cre_core cre_platform Qt6::Gui Qt6::Widgets Vulkan::Headers)
cre_set_warnings(cre)

# Windows build tree: copy the DLLs cre.exe needs next to it (vcpkg's applocal step
# does this only for vcpkg-built libraries, not for a prebuilt Qt), then the platform
# and style plugins, which Qt looks for relative to Qt6Core.dll. macOS and Linux find
# libraries and plugins through RPATH and Qt's install prefix. Installers are M6 work.
if(WIN32)
  add_custom_command(TARGET cre POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different $<TARGET_RUNTIME_DLLS:cre> "$<TARGET_FILE_DIR:cre>"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_FILE_DIR:cre>/platforms" "$<TARGET_FILE_DIR:cre>/styles"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:Qt6::QWindowsIntegrationPlugin>" "$<TARGET_FILE_DIR:cre>/platforms/"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different
      "$<TARGET_FILE:Qt6::QModernWindowsStylePlugin>" "$<TARGET_FILE_DIR:cre>/styles/"
    COMMAND_EXPAND_LISTS
    VERBATIM)
endif()
