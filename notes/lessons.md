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
- **LESSON-BUILD-002:** the official prebuilt macOS Qt lacks Vulkan (`QT_FEATURE_vulkan -1`,
  no `QVulkanWindow`); build qtbase[vulkan] via vcpkg on macOS CI (release-only triplet,
  kept in the vcpkg binary cache).
