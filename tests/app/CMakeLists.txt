# Tests that need the Qt application.

# Viewport smoke test (PRD M0: "viewport shows a Vulkan-cleared surface"). Needs a
# display and a Vulkan driver, so it carries the `gpu` label; CI jobs without a GPU
# run ctest with `-LE gpu`.
add_test(NAME cre_smoke COMMAND cre --smoke)
set_tests_properties(cre_smoke PROPERTIES LABELS gpu TIMEOUT 60)

# Control for cre_headless_imports_no_qt_or_vulkan: the same check run on the Qt app
# must fail with the Qt-import message (not merely fail), which shows the check can
# detect a Qt import at all.
add_test(NAME cre_imports_qt_control
  COMMAND "${CMAKE_COMMAND}"
    "-DBINARY=$<TARGET_FILE:cre>"
    "-DTOOL=${import_tool}"
    "-DTOOL_ARG=${import_tool_arg}"
    "-DEXPECTED=${expected_import}"
    -P "${PROJECT_SOURCE_DIR}/cmake/CheckNoQtOrVulkanImports.cmake")
set_tests_properties(cre_imports_qt_control PROPERTIES
  PASS_REGULAR_EXPRESSION "imports 'qt6[^']*'; headless code must not link Qt or Vulkan")
