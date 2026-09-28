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
- **LESSON-UI-001:** a `QWindow` embedded with `QWidget::createWindowContainer` (the
  Vulkan viewport) ends Qt's Tab chain: keyboard users are trapped in it. Filter Tab /
  Shift+Tab on the window and move focus along the container's focus chain yourself.
- **LESSON-UI-002:** single-key window shortcuts (Space, A, F, 1..9) are tried before the
  focused widget sees the key, so a focused button in a dock can no longer be pressed
  with Space. Accept `ShortcutOverride` for unmodified keys on panel controls
  (`app/widget_keys.h`).
- **LESSON-UI-003:** `QAbstractItemView` emits `activated` on Enter and then *ignores*
  the key, so inside a `QDialog` Enter also presses the default button (OK). Consume
  Enter on the view with an event filter.
- **LESSON-TEST-002:** QtGui exports `qt_handleMouseEvent` / `qt_handleKeyEvent` (what
  Qt Test uses); declaring them gives synthetic input through the real shortcut map
  without linking Qt Test. A shortcut only fires if a window of the app is active.
- **LESSON-TEST-003:** driving the app with `SendInput` from PowerShell: call
  `SetProcessDPIAware()` first (else window rects and screenshots are DPI-virtualised
  and cropped), use `SwitchToThisWindow` when `SetForegroundWindow` is refused, and
  match dialog titles with a wildcard (Qt appends " - Cré" on Windows).
- **LESSON-BUILD-004:** MSVC `/W4` passes code that gcc `-Wshadow` and clang
  `-Wunused-variable` reject (an enumerator named like a namespace-scope alias; an unused
  local of a class type). Before pushing core code, run
  `g++ -std=c++20 -fsyntax-only -Wall -Wextra -Wpedantic -Wshadow -Werror -Isrc -Itests
  -isystem vcpkg_installed/x64-windows/include <file>` with the local Strawberry gcc; for
  `src/app` add `-isystem .../include/Qt6{,/QtCore,/QtGui,/QtWidgets}`. gcc 13 also
  flags `const T& r = f(x, makeTemporary())` (`-Wdangling-reference`): name the argument.
