# Cré

Free, open-source digital sculpting. A from-scratch replacement for the discontinued
Autodesk Mudbox, with ZBrush-class quad remeshing and automatic UVs, built for art and
design students on Windows, macOS and Linux.

*Cré* is Irish for clay. Working codename; rename freely.

## Status

M0 (Foundation) in progress: build system, core mesh and OBJ I/O, and an empty Vulkan
viewport. Current state and open items: `docs/STATUS.md`. Milestone plan: `docs/PRD.md`.

## Documents

| File | Purpose |
|---|---|
| `CLAUDE.md` | Instructions for Claude Code: stack, layout, rules, workflow |
| `docs/PRD.md` | Vision, scope, binding decisions, milestones M0–M6 with acceptance criteria, roadmap M7+ |
| `docs/ARCHITECTURE.md` | Module layering, data model, stroke pipeline, rendering, threading, file format, ADRs |
| `docs/MUDBOX_PARITY.md` | Behavioural spec: what parity with the final Mudbox release means, section by section |
| `docs/RESEARCH.md` | Prior art, technical problem analysis, library survey, licences, open questions |
| `docs/STATUS.md` | Created by Claude Code at M0; short, current list of what's in progress |

## System requirements

- A GPU with a Vulkan 1.3 driver (Windows, Linux; macOS through MoltenVK).
- **NVIDIA RTX-class GPU highly recommended** (other Vulkan 1.3 GPUs supported, including
  Apple Silicon via MoltenVK). Texture painting runs on the GPU (ARCHITECTURE ADR-023): on an
  RTX 3080 Laptop GPU an 8 k paint stroke (one 8192 x 8192 texture on a 1 M-face mesh, a
  50-pixel brush, a 200 Hz pen moving 2000 px/s) shows each pen sample within 21-22 ms at the
  95th percentile (spacing 0.1 and 0.25 of the radius; target 32 ms), where the CPU path
  needs 2.2-2.8 s at spacing 0.1 and 0.3-0.4 s at 0.25. GPU work is about 1-2 ms per dab.
  Slower GPUs paint the same pixels (checked against the CPU reference) with more lag; GPUs
  that cannot run the paint shaders paint on the CPU, and so does `cre --paint-cpu`.
- A paint channel's GPU tiles use up to half the GPU's memory (an 8 k layer fully painted is
  256 MB in 8-bit RGBA, 1 GB in float); a stroke that needs more is painted on the CPU.

## Getting started

Prerequisites: CMake 3.28 or newer, a C++20 compiler (Visual Studio 2022 on Windows,
Clang on macOS, GCC on Linux), Ninja on macOS/Linux, a Vulkan-capable GPU driver, and
[vcpkg](https://github.com/microsoft/vcpkg). The `VCPKG_ROOT` environment variable must
point at your vcpkg checkout; the presets load its toolchain from there.

```
git clone <repo> cre && cd cre
cmake --preset windows-msvc-debug     # or macos-clang-debug / linux-gcc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

The first configure builds every dependency, including Qt, from source through vcpkg.
That takes around 90 minutes on a fast machine; later configures reuse vcpkg's binary
cache and take seconds. To use an already-installed Qt 6.7+ instead, configure with
`-DVCPKG_MANIFEST_FEATURES= -DCMAKE_PREFIX_PATH=<path to Qt>` (CI does this on Windows and Linux).
The Qt must be built with Vulkan support; the official prebuilt macOS Qt is not, so on
macOS use the vcpkg-built Qt.

`cre --smoke` opens the viewport, checks that it clears to the expected colour, and
exits 0 on success.

## Licence

Apache-2.0. No GPL dependencies (see `docs/RESEARCH.md` §5).
