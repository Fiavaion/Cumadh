# Linux install rules: `cmake --install --prefix <AppDir>/usr` lays out an FHS tree, the input
# of the AppImage built by tools/package_linux.sh (ADR-029). Included by CreInstall.cmake, which
# has already installed cre into bin/, the assets into share/cre/assets and the licence texts
# into share/doc/cre.
#
#   bin/cre, bin/qt.conf               qt.conf: Qt's plugins are in ../plugins
#   lib/                               filled by linuxdeploy, not by these rules
#   plugins/platforms/libqxcb.so       Qt's X11 platform integration (the only one vcpkg's Qt
#                                      builds on Linux; Wayland sessions run it through XWayland)
#   share/applications/cre.desktop     the menu entry, opening .cre files
#   share/icons/hicolor/256x256/apps/cre.png
#   share/mime/packages/cre.xml        the .cre type (application/x-cre)
#   share/cre/assets, share/cre/docs,  from CreInstall.cmake
#   share/doc/cre
#
# The libraries are left to linuxdeploy, which keeps a list of those every distribution has and
# that must come from the system (glibc, X11 and xcb, fontconfig, the GPU's libGL and
# libvulkan), and bundles the rest. The Vulkan loader is the system's (libvulkan1 or
# vulkan-loader): it is what finds the GPU driver's own Vulkan ICD. Qt opens it at run time;
# Cré links none (ADR-005).

# Where linuxdeploy puts the libraries; it rewrites this to the same.
set_property(TARGET cre PROPERTY INSTALL_RPATH "$ORIGIN/../lib")

install(FILES "$<TARGET_FILE:Qt6::QXcbIntegrationPlugin>"
  DESTINATION plugins/platforms
  COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/qt.conf"
  DESTINATION bin
  COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/cre.desktop"
  DESTINATION share/applications
  COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/cre.png"
  DESTINATION share/icons/hicolor/256x256/apps
  COMPONENT cre)
install(FILES "${PROJECT_SOURCE_DIR}/packaging/linux/cre-mime.xml"
  DESTINATION share/mime/packages
  RENAME cre.xml
  COMPONENT cre)
