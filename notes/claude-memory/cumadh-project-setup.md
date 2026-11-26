---
name: cumadh-project-setup
description: Non-obvious local environment facts for building and formatting Cumadh on this machine.
metadata:
  node_type: memory
  type: project
  originSessionId: c790e5c8-2350-44f5-b238-a1e7964a467c
  modified: 2026-09-27T15:15:30.508Z
---

# Cumadh project setup — environment facts

- **vcpkg:** installed at `D:\vcpkg`. `VCPKG_ROOT` is set as a user environment
  variable pointing there — required by the `windows-msvc*` CMake presets.
- **Vulkan SDK:** version 1.4.357.0, installed at `C:\VulkanSDK`. Installed via
  `winget install KhronosGroup.VulkanSDK` — **not** `LunarG.VulkanSDK` (different
  winget package id; the KhronosGroup one is the correct/current one to use here).
- **clang-format:** LLVM 23.1.2 provides it. Used by `tools/check_format.py`.
- **Local Qt build:** building `qtbase` via vcpkg locally takes ~90 minutes; the vcpkg
  binary cache keeps rebuilds fast after the first build. CI does not build Qt from
  vcpkg — it uses a prebuilt official Qt install instead (2-vCPU private runners can't
  build qtbase in CI time; see `notes/lessons.md` LESSON-BUILD-001 in the repo).
