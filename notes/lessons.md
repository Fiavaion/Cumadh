# Lessons Ledger — Cré

Tag insights inline in code/commits as `LESSON-{ARCH|BUG|PERF|API|UI|TEST|BUILD}-NNN`
where they occur, and consolidate them here via `/lessons`. Capture as they happen, not
retrospectively.

## Log

- **LESSON-BUILD-001:** vcpkg-built Qt cannot build in CI on 2-vCPU private runners
  (qtbase takes ≈ 64 min on 16 threads locally, far longer on 2 vCPUs). Use prebuilt
  official Qt in CI instead of building it from vcpkg there.
- **LESSON-BUG-001:** libc++ has no floating-point `std::from_chars` and its
  `istream`-based parsing path rejects subnormals via `ERANGE`. Use `fast_float` for
  bit-exact float parsing everywhere (OBJ import/export and elsewhere), not
  `std::from_chars` or `istream`.
- **LESSON-BUG-002:** Qt 6.10/6.11 `QVulkanWindow` signals one render-finished semaphore
  per frame in flight, not per swapchain image, so recent validation layers report
  `VUID-vkQueueSubmit-pSignalSemaphores-00067` intermittently. It is Qt's code, not
  ours: `app/vulkan_validation.cpp` logs it as a warning and does not count it.
- **LESSON-BUG-003:** with `glslc --target-env=vulkan1.3`, GLSL `discard` compiles to
  `OpDemoteToHelperInvocation`, which needs the `shaderDemoteToHelperInvocation` device
  feature (validation error otherwise). Write alpha 0 with blending instead, or enable it.
- **LESSON-BUILD-003:** vcpkg `qttools[linguist]` depends on `qttools[designer]`, which
  needs `qtbase[network,png]`: adding it changes qtbase's ABI hash and rebuilds all of Qt
  (about an hour locally). The vcpkg root lock also blocks every other vcpkg run on the
  machine meanwhile. The official prebuilt Qt (aqt default install) already ships
  `lupdate`/`lrelease`.
- **LESSON-TEST-001:** to screenshot a Vulkan window on Windows use `PrintWindow(hwnd,
  hdc, PW_RENDERFULLCONTENT)`; `CopyFromScreen` captures whatever window is on top when
  the foreground switch is refused.
- **LESSON-BUILD-002:** the official prebuilt macOS Qt lacks Vulkan (`QT_FEATURE_vulkan -1`,
  no `QVulkanWindow`); build qtbase[vulkan] via vcpkg on macOS CI (release-only triplet,
  kept in the vcpkg binary cache).
