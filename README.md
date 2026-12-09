# Cumadh

Free, open-source digital sculpting. A from-scratch replacement for the discontinued
Autodesk Mudbox, with a quad remesher and automatic UV unwrapping, built for art and
design students on Windows, macOS and Linux.

*Cumadh* is Irish for shaping or forming. Until 2026-11-25 it was called *Cré* (clay); its
`.cre` projects and `cre-*` settings files still open.

## Status

**Beta (0.1.0).** Windows: download `Cumadh-0.1.0-x64.msi` from
[Releases](https://github.com/Fiavaion/Cumadh/releases) (unsigned: see
[Installing on Windows](docs/user/install-windows.md)). macOS and Linux: build from source for now.
Remesh, Guide Curves and Auto UV are early-beta features and say so in the app.

The planned feature set (milestones M0 to M6 in [docs/PRD.md](docs/PRD.md)) is implemented
on `main`, and CI builds and tests it on Windows, macOS and Linux. Still open:

- the installer has not been run on a fresh Windows 11 lab image;
- the macOS app bundle has never been built or launched on a real Mac;
- the Windows installer and the app are not code-signed;
- no usability test with students has been held yet.

The current state, in detail, is in [docs/STATUS.md](docs/STATUS.md); known gaps and their
cost are in [TECHNICAL_DEBT.md](TECHNICAL_DEBT.md). Expect bugs, and keep copies of work
you care about.

## What it does

- **Sculpting:** Mudbox-style brushes with falloff curves, stamps and stencils, mirror and
  topological symmetry, freezing, and pressure-sensitive tablet input.
- **Subdivision levels and sculpt layers:** Catmull-Clark multiresolution (OpenSubdiv), with
  layers you can blend and toggle.
- **Painting:** texture painting on the GPU with paint layers, materials and lights.
- **Map extraction:** normal, displacement, vector displacement, ambient occlusion and
  cavity maps.
- **Quad remeshing and automatic UVs:** QuadriFlow and xatlas, with guide curves and
  decimation.
- **Files:** `.cumadh` projects with autosave and crash recovery; OBJ, FBX, PLY and STL
  import; OBJ and FBX export.

The user guide starts at [docs/user/index.md](docs/user/index.md). If you are coming from
Mudbox, see [Moving your work from Mudbox](docs/user/migrating-from-mudbox.md).

## System requirements

- A GPU with a Vulkan 1.3 driver (Windows and Linux; macOS through MoltenVK).
- An NVIDIA RTX-class GPU is recommended. Other Vulkan 1.3 GPUs are supported, including
  Apple silicon, but most measurements so far were taken on an RTX 3080 Laptop GPU. GPUs
  that cannot run the paint shaders paint on the CPU, which is much slower at large texture
  sizes.
- GPU painting uses up to half the GPU's memory (an 8 k layer fully painted is 256 MB in
  8-bit RGBA, 1 GB in float); a stroke that needs more is painted on the CPU, with a message
  saying so.

## Building from source

Prerequisites: CMake 3.28 or newer, a C++20 compiler (Visual Studio 2022 on Windows, Clang
on macOS, GCC on Linux), Ninja on macOS and Linux, a Vulkan-capable GPU driver, and
[vcpkg](https://github.com/microsoft/vcpkg). The `VCPKG_ROOT` environment variable must
point at your vcpkg checkout; the presets load its toolchain from there.

```
git clone https://github.com/Fiavaion/Cumadh.git
cd Cumadh
cmake --preset windows-msvc-debug     # or macos-clang-debug / linux-gcc-debug
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug
```

The first configure builds every dependency, including Qt, from source through vcpkg. That
takes around 90 minutes on a fast machine; later configures reuse vcpkg's binary cache and
take seconds. To use an already-installed Qt 6.7+ instead, configure with
`-DVCPKG_MANIFEST_FEATURES= -DCMAKE_PREFIX_PATH=<path to Qt>` (CI does this on Windows and
Linux). The Qt must be built with Vulkan support; the official prebuilt macOS Qt is not, so
on macOS use the vcpkg-built Qt.

`cumadh --smoke` opens the viewport, checks that it clears to the expected colour, and exits
0 on success. Tests labelled `gpu` need a real GPU.

Packaging (an MSI on Windows, a DMG on macOS, an AppImage on Linux) is described in the
install pages of the user guide: [Windows](docs/user/install-windows.md),
[macOS](docs/user/install-macos.md), [Linux](docs/user/install-linux.md).

## Documentation

| File | Purpose |
|---|---|
| [docs/user/](docs/user/index.md) | The user guide (also opened by F1 in the app) |
| [docs/PRD.md](docs/PRD.md) | Vision, scope, binding decisions, milestones with acceptance criteria |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | Module layout, data model, threading, rendering, file format, decision records |
| [docs/MUDBOX_PARITY.md](docs/MUDBOX_PARITY.md) | What behavioural parity with the final Mudbox release means |
| [docs/RESEARCH.md](docs/RESEARCH.md) | Prior art, library survey, licences |
| [docs/STATUS.md](docs/STATUS.md) | What works, what is broken, what is next |
| [CLAUDE.md](CLAUDE.md) | Working rules for AI coding agents; much of Cumadh is written with Claude Code |

## Contributing and security

See [CONTRIBUTING.md](CONTRIBUTING.md) for how to build, test and send a change, and
[SECURITY.md](SECURITY.md) for how to report a vulnerability privately.

## Licence

Apache-2.0; see [LICENSE](LICENSE). Cumadh has no GPL dependencies
([docs/RESEARCH.md](docs/RESEARCH.md), Licences). The libraries vendored under
[third_party/](third_party/) (QuadriFlow, ufbx, xatlas) keep their own licence files.

Cumadh is an independent project. It is not affiliated with or endorsed by Autodesk or
Maxon, and contains none of their code or assets. Mudbox is a trademark of Autodesk, Inc.;
ZBrush is a trademark of Maxon Computer GmbH.
