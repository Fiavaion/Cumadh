# Linux install rules: `cmake --install --prefix <AppDir>/usr` lays out an FHS tree, the input
# of the AppImage built by tools/package_linux.sh (ADR-029). Included by CumadhInstall.cmake, which
# has already installed cumadh into bin/, the assets into share/cumadh/assets and the licence texts
# into share/doc/cumadh.
#
#   bin/cumadh, bin/qt.conf               qt.conf: Qt's plugins are in ../plugins
#   lib/                               filled by linuxdeploy, not by these rules
#   plugins/platforms/libqxcb.so       Qt's X11 platform integration (the only one vcpkg's Qt
#                                      builds on Linux; Wayland sessions run it through XWayland)
#   share/applications/cumadh.desktop     the menu entry, opening .cumadh files
#   share/icons/hicolor/256x256/apps/cumadh.png
#   share/mime/packages/cumadh.xml        the .cumadh type (application/x-cumadh)
#   share/cumadh/assets, share/cumadh/docs,  from CumadhInstall.cmake
#   share/doc/cumadh
#
# The libraries are left to linuxdeploy, which keeps a list of those every distribution has and
# that must come from the system (glibc, X11 and xcb, fontconfig, the GPU's libGL and
# libvulkan), and bundles the rest. The Vulkan loader is the system's (libvulkan1 or
# vulkan-loader): it is what finds the GPU driver's own Vulkan ICD. Qt opens it at run time;
# Cumadh links none (ADR-005).

# Where linuxdeploy puts the libraries; it rewrites this to the same.
set_property(TARGET cumadh PROPERTY INSTALL_RPATH "$ORIGIN/../lib")

install(FILES "$<TARGET_FILE:Qt6::QXcbIntegrationPlugin>"
  DESTINATION plugins/platforms
  COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/qt.conf"
  DESTINATION bin
  COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/cumadh.desktop"
  DESTINATION share/applications
  COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/cumadh.png"
  DESTINATION share/icons/hicolor/256x256/apps
  COMPONENT cumadh)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/cumadh-mime.xml"
  DESTINATION share/mime/packages
  RENAME cumadh.xml
  COMPONENT cumadh)
