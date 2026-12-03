# RESEARCH.md — Cumadh

Survey of the problem space, prior art, and the library/stack options that led to the
binding decisions in `PRD.md`. Update this when a decision is revisited.

## 1. Problem statement

Autodesk has discontinued Mudbox. It was the last mainstream sculpting tool with a
Maya-style navigation model, a multiresolution (Catmull-Clark) workflow, and a clean,
teachable UI. ZBrush (Maxon, subscription) now holds an effective monopoly on
professional sculpting; Blender's sculpt mode is capable but its workflow, navigation
and UI conventions are a poor match for students moving between Maya, Mudbox and ZBrush.

Goal: a free, open-source, cross-platform application that (1) reproduces Mudbox's
final feature set and feel, (2) adds ZBrush's two most-missed pieces — quad remeshing
and automatic UVs — and (3) becomes a platform for novel workflows.

## 2. Prior art and what to learn from each

| Tool | Take | Leave |
|---|---|---|
| Mudbox (final) | Multires levels, sculpt + paint layer system, Maya navigation, stamps/stencils, vector displacement extraction, Ptex, camera bookmarks, docked UI, curve-based falloff | Slow viewport on dense meshes, no remesher, no auto-UV, weak masking/polygroups |
| ZBrush | ZRemesher (guide curves, symmetry, polygroup awareness), UV Master (protect/attract painting), DynaMesh, polygroups, masking workflow | Non-standard navigation and UI, 2.5D pixol model, subtool-not-scene model |
| Blender sculpt | Open reference for brush maths, multires + vector displacement bake, Voxel and QuadriFlow remesh, Smart UV, dyntopo | Its UI/navigation and everything-app scope |
| 3D-Coat | Voxel sculpting, Autopo, PBR paint | Closed source |
| Nomad Sculpt | Excellent tablet UX, small-codebase philosophy | Mobile-first |

Blender's sculpt code is GPL: it may be **read to understand** algorithms; **no code may
be copied**. Mudbox/ZBrush behaviour is documented from the user manuals and from use,
never from binaries.

## 3. Core technical problems

### 3.1 Mesh representation
Sculpting needs fast vertex-neighbour queries, per-level multires storage, per-layer
displacement storage, spatial acceleration for brush hit-testing, and incremental GPU
upload of dirty regions.

- **Base mesh:** indexed faces + adjacency tables (vertex→faces, vertex→vertices,
  edge table). Half-edge is only needed if topology editing beyond remesh is added.
- **Multires:** OpenSubdiv `Far::TopologyRefiner` for uniform Catmull-Clark
  refinement. Each level stores an array of vertex positions. Each **layer** stores
  per-vertex offsets in the local tangent frame of the *smoothed* position at that
  level, so layers survive edits to lower levels — this is the Mudbox layer model.
- **Acceleration:** BVH over base-level faces, refined at hit time to the active level.
  Blender's PBVH (bounding-volume hierarchy over vertex nodes) is the public reference
  concept; we build our own.
- **Dirty tracking:** per-BVH-node dirty flags → partial vertex/normal buffer updates.

### 3.2 Brush engine
A Mudbox brush is: falloff curve (editable spline), size, strength, stamp (alpha image),
stencil (screen-projected image), spacing / steady stroke, symmetry (axis, tangent,
topological), and a per-tool operator (Sculpt, Smooth, Grab, Pinch, Flatten, Foamy,
Spray, Repeat, Imprint, Wax, Scrape, Fill, Knife, Smear, Bulge, Amplify, Contrast,
Freeze, Mask, Erase).

Stroke pipeline: tablet events → steady-stroke smoothing → spacing resampling →
per-dab hit test → per-vertex weight = falloff(d / r) × stamp sample × pressure map
→ operator applies displacement → dirty flags → GPU upload.

Falloff curves are a small set of control points (≤ 8) evaluated as a Catmull-Rom
spline over [0,1], baked into a 256-entry LUT per stroke. See `MUDBOX_PARITY.md` §4.

### 3.3 Map extraction
- **Normal maps:** ray from low-level (or separate target) surface to high-level
  surface; tangent- or object-space; configurable search distance, supersampling,
  edge padding. Tangent basis = MikkTSpace (zlib, public reference implementation).
- **Displacement (scalar):** signed distance along the normal, 32-bit float
  EXR/TIFF; absolute or normalised.
- **Vector displacement:** full 3D offset in tangent, object, world, or *absolute
  tangent* space. Absolute tangent is what Maya/Arnold/Mari/RenderMan expect and is
  the one free tools most often get wrong. Golden-image test suite is mandatory.
- **AO / cavity:** hemisphere sampling per texel.
- UV-space rasterisation with conservative coverage; UDIM tile support.
- As built: `src/bake`, ARCHITECTURE ADR-016 (target, frames, correspondence) and
  ADR-017 (vector displacement spaces); validated in Blender and Arnold by
  `tools/vdm_validate.py`.

### 3.4 Quad remeshing
- **QuadriFlow** (BSD-3-Clause with the LBNL enhancements paragraph; first listed here as
  Apache-2, which its LICENSE.txt is not): robust, all-quad output, sharp-feature preservation,
  used in Blender. No native guide-curve support. As built (M5, ADR-024): vendored in
  `third_party/quadriflow` without Boost, with field constraints for features and borders.
- **Instant Meshes** (BSD-3): orientation-field painting maps well to ZRemesher's
  guide curves; pure-quad option.
- **Decimation** (PRD M5 "for export", and pre-coarsening a dense source before QuadriFlow,
  ADR-024 amendment): Cumadh's own Garland-Heckbert quadric decimation with half-edge collapses
  (`src/remesh/decimate.h`), no dependency; meshoptimizer's simplifier (MIT) was the model for
  collapsing in passes, not taken as a dependency (dependency freeze).
- Plan: QuadriFlow as the default engine; add guide-curve → orientation-field
  constraints (Instant Meshes approach) in M5. Polygroup-aware boundaries via hard
  edge constraints. Target-polycount, adaptive density, symmetry. As built (M5 guides slice,
  ADR-026): curves drawn on the surface set QuadriFlow's orientation constraints (CQ, CQw,
  the arrays QuadriFlow kept from Instant Meshes) as Instant Meshes constrains its strokes:
  hard on a band half a quad wide, carried up the hierarchy, eased out to two quads on the
  finest level. Loops follow the curves once a loop spans about seven quads.

### 3.5 Auto UV
- **xatlas** (MIT): charting + parameterisation + packing with good defaults.
- UV Master-style protect/attract painting → per-face chart-segmentation weights
  (xatlas exposes per-face options; a light fork may be needed).
- Symmetry-aware unwrap: unwrap one half, mirror. Seam painting for manual control.
- As built (M5, ADR-025): xatlas's options are global, so the light fork was needed, both
  for per-edge costs (protect, attract, forced seams) and to keep a polygon's triangles in
  one chart (third_party/xatlas/FORK.md).

### 3.6 Rendering
Interactive at 20–50 M polygons on lab hardware (mid-range NVIDIA, Intel Arc, Apple
M-series). Needs partial buffer updates, matcap and PBR lit modes, per-level
wireframe, mask/freeze overlay, per-layer visibility, screen-space stencil overlay,
optional SSAO, GPU id-buffer picking.

Considered: raw Vulkan, wgpu-native, bgfx, Diligent Engine. Chosen **Vulkan 1.3
behind a small in-house RHI**, MoltenVK on macOS. Reasons: fully open; no runtime
abstraction cost; dynamic rendering + timeline semaphores keep the RHI small; best
tooling (RenderDoc); keeps compute-shader brush evaluation open for later. bgfx was a
close second (simpler, but less control over partial updates).

### 3.7 UI framework
Considered Qt 6, Dear ImGui, custom. Chosen **Qt 6**: docking, tablet events, file
dialogs, i18n, accessibility, HiDPI on all three OSes, and the team already knows Qt
from PySide6 work. ImGui remains an option for in-viewport overlays (HUD, radial
menus). Qt LGPL dynamic linking is compatible with Apache-2 Cumadh.

### 3.8 Tablet input
- Windows: Qt handles Wintab and Windows Ink; expose a preference to choose.
  Implemented in M1 (`platform/tablet_api.h`, Preferences > Tablet): Qt 6 uses Windows
  Ink (WM_POINTER) by default and switches a running app to Wintab through its Windows
  native interface (`QWindowsApplication::setWinTabEnabled`, private API), which fails
  without the vendor's `wintab32.dll`. Qt 6.11's windows platform plugin rejects the
  Qt 5 option `-platform windows:nowmpointer` ("Unknown option"); only
  `tabletabsoluterange=` remains.
- macOS: `NSEvent` pressure/tilt via Qt. No choice to offer.
- Linux: XInput2 / Wayland via Qt. No choice to offer.
Pressure → size/strength mapping is per-brush with editable curves, as in Mudbox.

### 3.9 File formats
- Project: `.cumadh` — zip container: `manifest.json`, base mesh, per-level/per-layer
  displacement blobs, paint layers (EXR/PNG or Ptex), cameras, brush presets.
  Versioned schema from v1.
- Import/export: OBJ, FBX (ufbx read; export by Cumadh's own binary FBX 7.4 writer, ADR-021),
  PLY, STL, USD (M6+). As built (ADR-020): `.cumadh` v1 is a minizip-ng zip with a JSON
  manifest, versioned binary blobs and PNG/EXR paint tiles; levels are rebuilt on load.
- Maps: EXR (32f), TIFF (16/32), PNG (8/16), Ptex.
- Mudbox `.mud`: not importable. No public specification or reader exists and reverse
  engineering is excluded; migration goes through OBJ/FBX and images (ADR-029,
  `docs/user/migrating-from-mudbox.md`).

### 3.10 Text-to-tileable-texture via ComfyUI (M10 input, researched 2026-10-03)
Not verified against a running server; web facts from docs and community sources.
- **Architecture:** Cumadh is an HTTP client of a ComfyUI the user installs and runs
  (default `localhost:8188`, configurable; Cumadh never launches it, as the port has no
  auth). Talking to a separate process keeps ComfyUI's GPL-3 out of Cumadh; Cumadh never
  bundles ComfyUI, custom nodes or model weights. API: `POST /prompt` (API-format
  workflow JSON) → `prompt_id`; progress on `/ws` (needs Qt WebSockets, a new dep) or
  poll `GET /history/{id}`; image via `GET /view`; cancel `POST /interrupt`; health
  `GET /system_stats`. Workflow JSON is not stable across ComfyUI versions: pin it and
  self-test at startup. Prior art (design reference only, GPL-3): krita-ai-diffusion.
- **Entry point:** the result is an ordinary imported texture (ADR-015 OIIO path) assigned
  to a material channel (ADR-018/022). No new storage.
- **Tiling:** default to offset-and-inpaint (roll 50 %, inpaint the seam cross); works for
  every model family. Circular-padding nodes (spinagon/ComfyUI-seamless-tiling, GPL-3)
  are SD1.5/SDXL-only, optional if the user has them.
- **PBR maps:** height/roughness/AO derived in Cumadh by classical image passes (no model);
  Marigold v2 (Apache-2.0) via ComfyUI as an optional better-normals path. Exclude
  StableNormal (CC BY-NC-SA) and do not depend on DeepBump (GPL-3).
- **Prompt rewriting:** optional local Ollama step; not required.
- **Models to recommend:** FLUX.1-schnell (Apache-2.0); SDXL base (OpenRAIL++-M, use
  restrictions). Never default to FLUX.1-dev (non-commercial) or SD3.5 (community
  licence, enterprise above ~$1M revenue). Fine-tunes carry their own terms.
- **Effort:** minimal client 3–5 days; full UX (progress, cancel, timeouts, no-ComfyUI and
  no-GPU messages, PBR derivation) 3–4 weeks. The native ONNX Runtime alternative
  is 6–10+ weeks and brings model choice into Cumadh's own release.

## 4. Platform strategy

Develop and debug on Windows (the target fleet). CI builds all three platforms from
the first commit. Rationale in PRD §Decisions D1–D3.

## 5. Licences of planned dependencies

| Library | Licence | Use |
|---|---|---|
| Qt 6 | LGPL-3 (dynamic) | UI. Built by vcpkg locally and in macOS CI (the official prebuilt macOS Qt has no Vulkan); Windows and Linux CI use the official prebuilt LGPL Qt binaries (install-qt-action). Always dynamically linked |
| Vulkan SDK / MoltenVK | Apache-2 | GPU. Shipped inside the macOS app (M6, ADR-029): the Khronos Vulkan loader (`libvulkan.1.dylib`) and MoltenVK (`libMoltenVK.dylib`) from the LunarG Vulkan SDK for macOS (preferred) or Homebrew's `vulkan-loader` and `molten-vk`, not from vcpkg (no MoltenVK port); loaded at run time, never linked; the Apache-2.0 terms go to `licenses/` |
| Vulkan-Headers (vcpkg `vulkan-headers`) | Apache-2 or MIT | GPU headers; build infrastructure (M0) |
| Vulkan-Loader (vcpkg `vulkan-loader`) | Apache-2 | Vulkan loader; build infrastructure (M0) |
| OpenSubdiv | Apache-2 (modified: Pixar's trademark clause) | Multires (M2, ADR-008). vcpkg port `opensubdiv` 3.5.0, the version at our vcpkg baseline, with `default-features` off, so none of the port's features: no CUDA, OpenCL, OpenGL, DirectX, GLEW, GLFW, OpenMP, TBB, Ptex, examples or tutorials. Cumadh links only the CPU library (`osdCPU`: Far, Vtr, Sdc), in `cumadh_core`; static on Windows (the port allows nothing else there), shared on macOS and Linux. On macOS the port also builds its Metal backend library (`NO_METAL=OFF` in its portfile), which Cumadh does not link. No transitive dependencies |
| QuadriFlow | BSD-3-Clause with the LBNL "Enhancements" paragraph (SPDX `BSD-3-Clause-LBNL`), verified from upstream `LICENSE.txt` at 810b7a0 (this table first said Apache-2; Blender's `README.blender` says MIT; both wrong for the upstream file) | Remesh (M5, ADR-024). Vendored in `third_party/quadriflow` (the files the remesher needs, Cumadh's changes in `patches/cumadh.patch`, `README.cumadh.md`), static library `cumadh_quadriflow` linked privately by `cumadh_remesh`. The enhancements paragraph licenses improvements published without another licence back to QuadriFlow's authors; Cumadh's are published under Apache-2.0, so it does not reach them |
| LEMON 1.3.1 (as bundled by QuadriFlow) | BSL-1.0 | QuadriFlow's graphs and flow algorithms (M5). 22 headers vendored in `third_party/quadriflow/3rd/lemon-1.3.1`, header-only (`LEMON_ONLY_TEMPLATES`) |
| Boykov-Kolmogorov max flow (Blender's `extern/quadriflow/patches/boykov_kolmogorov_max_flow.hpp`) | MIT (adapted from Boost.Graph's header, Copyright 2006 Stephan Diederich, which Boost offers under MIT or BSL-1.0) | QuadriFlow's integer solve without Boost (M5). Vendored in `third_party/quadriflow/3rd/boykov_kolmogorov` |
| PCG32 (Wenzel Jakob's tiny version, as bundled by QuadriFlow) | Apache-2 | QuadriFlow's random initial field (M5). One header |
| OpenMP runtime (MSVC `vcomp`, GCC `libgomp`) | compiler runtime (libgomp: GPL-3 with the GCC Runtime Library Exception) | QuadriFlow's parallel field solves (M5), where the compiler has OpenMP; not on Apple clang (it would need libomp, a new dependency). Part of the compiler's runtime, not a library Cumadh adds |
| Instant Meshes | BSD-3 | Remesh (orientation fields). The guide curves (M5, ADR-026) follow its method for stroke constraints (Jakob et al., "Instant Field-Aligned Meshes", SIGGRAPH Asia 2015) on QuadriFlow's arrays; no Instant Meshes code is copied, so no notice is carried. Any code taken from it later keeps its BSD-3 notice in the file |
| Blender Studio Human Base Meshes v1.4.1 (assets, not code) | CC0 (each asset's metadata in the bundle) | Starter models: the 13 human starters (heads, skulls, bodies, hands, feet; fix request C-003; `assets/README.md`, `assets/starters/index.json`) |
| xatlas | MIT (also credits thekla_atlas, MIT, and NVIDIA's code it derives from) | Auto UV (M5, ADR-025). Vendored in `third_party/xatlas` from jpcy/xatlas at commit f700c77 (2022-07-26, head of master; no release tags): `xatlas.cpp`, `xatlas.h`, `LICENSE`, with Cumadh's light fork (polygon cohesion and per-edge seam costs, `FORK.md`): vcpkg has no `xatlas` port at our baseline. Built as `cumadh_xatlas` (optimised in every configuration), linked privately by `cumadh_uv`. No dependencies beyond the C++ standard library and threads |
| Ptex | BSD-3 | UV-less paint |
| OpenImageIO | Apache-2 | Image files: EXR, TIFF, PNG, JPEG (M4, ADR-015). vcpkg port `openimageio` 3.1.14 with `default-features` off, so none of the port's features: no tools, viewer, Python, ffmpeg, libraw, OpenCV, OpenJPEG, WebP, HEIF, JPEG XL, GIF or FreeType. Linked only by `cumadh_io` (`src/io/image`), privately; dynamic on every platform (DLL on Windows). vcpkg.json also pins two of its transitive ports to fewer features: `tiff` (ZIP and JPEG compression, not LZMA) and `minizip-ng` (zlib only: not bzip2, LZMA, zstd, or OpenSSL for WinZip AES on Linux) |
| MikkTSpace | zlib | Tangent space of baked normal and vector displacement maps (M4, ADR-016). vcpkg port `mikktspace` (2020-10-06, port version 3: Morten Mikkelsen's reference `mikktspace.c` at commit 3e895b4), a static C library linked privately by `cumadh_bake`. No transitive dependencies |
| ufbx | MIT (or public domain, Unlicense) | FBX read (M1). Vendored in `third_party/ufbx` at release v0.23.1 (`ufbx.c`, `ufbx.h`, `LICENSE`): vcpkg has no `ufbx` port at our baseline |
| Assimp | BSD-3 | Misc import/export. Not used for FBX export: Cumadh writes binary FBX 7.4 itself (ADR-021) |
| GLM | MIT | Maths |
| Eigen (vcpkg `eigen3` 5.0.1) | MPL-2 | QuadriFlow's linear solves (M5, ADR-024) and Auto UV's few-seams flattening (LSCM and ARAP with SparseLU, ADR-034). Header-only, used through `cumadh_quadriflow` and `cumadh_uv_solver` only, built with `EIGEN_MPL2_ONLY` (refuses the few files under other licences; since Eigen 3.4 the simplicial Cholesky QuadriFlow prefers is MPL-2 too) and `EIGEN_DONT_PARALLELIZE`. No transitive dependencies |
| Catch2 | BSL-1.0 | Tests |
| spdlog | MIT | Logging |
| nlohmann/json | MIT | Not used: the `.cumadh` manifest and its JSON entries use Cumadh's own `core/json` (shortest round-trip numbers; ADR-020) |
| minizip-ng 4.1 (vcpkg `minizip-ng`, feature `zlib` only) | Zlib | The `.cumadh` zip container (M4, ADR-020). Already built for OpenColorIO (below), so it adds no port; chosen over libzip (BSD-3) and miniz (MIT) for that. Linked privately by `cumadh_io` and included only by `src/io/project/zip_archive.cpp` (a link-graph check on the engines and a source-scan ctest); static on Windows, shared on macOS and Linux |
| fast_float (vcpkg `fast-float`) | MIT (tri-licensed Apache-2 / BSL-1.0 / MIT) | Locale-independent, correctly rounded float parsing in OBJ reading (M0) |
| Vulkan Memory Allocator (vcpkg `vulkan-memory-allocator`) | MIT | GPU buffer and image memory in the RHI, `src/gpu` (M1). Header-only, compiled into `cumadh_gpu` |
| shaderc / glslc (vcpkg `shaderc`, host tool) | Apache-2 | GLSL → SPIR-V compiler run at build time (M1). Never linked into Cumadh; the SPIR-V it emits is Cumadh's own |
| Qt Linguist tools (vcpkg `qttools[linguist]`; prebuilt Qt in Windows/Linux CI) | LGPL-3 / GPL-3 (tools) | `lupdate` / `lrelease` for the `.ts` → `.qm` translations (M1). Build-time tools only; no Qt Tools library is linked |
| WiX Toolset 5.0.2 (.NET global tool `wix`, extension `WixToolset.UI.wixext` 5.0.2) | MS-RL | Builds the Windows MSI (M6, ADR-027, `tools/package_windows.py`). A build tool only: no WiX binary is shipped or linked; the MSI it writes (with the standard WixUI dialogs compiled into it) is Cumadh's output, not a work under MS-RL. Pinned to 5.x: check the licence terms again before moving to WiX 6, whose releases added an Open Source Maintenance Fee for some users |
| linuxdeploy (continuous build; its AppImage bundles linuxdeploy-plugin-appimage and appimagetool) | MIT | Builds the Linux AppImage (M6, ADR-029, `tools/package_linux.sh`): copies the libraries into the AppDir and sets their RPATHs. A build tool only; record the SHA-256 of the copy used with each release |
| AppImage type 2 runtime (prepended to every AppImage by appimagetool) | MIT; the current static runtime embeds squashfuse (BSD-2), zstd and zlib, and libfuse (LGPL-2.1) | Mounts the AppImage at start-up (M6, ADR-029). A separate program shipped in the same file as Cumadh, not linked with it; the LGPL part is to be confirmed against the release used and with the user (TECHNICAL_DEBT.md TD-036) |
| Xcode command line tools (`codesign`, `xcrun notarytool`, `xcrun stapler`, `hdiutil`, `install_name_tool`, `otool`, `lipo`, `spctl`) | Apple (proprietary, part of macOS / Xcode) | Assemble, sign, notarise and check the macOS app and DMG (M6, ADR-029, `tools/package_macos.sh`, `packaging/macos/fixup_bundle.cmake`). Build tools only; nothing from them is shipped |

Transitive dependencies pulled in by the libraries above (vcpkg builds them; none is
used directly by Cumadh code):

| Library | Licence | Pulled in by |
|---|---|---|
| fmt | MIT | spdlog, OpenImageIO |
| double-conversion | BSD-3 | Qt |
| PCRE2 | BSD-3 (with PCRE2 exception) | Qt |
| zlib | zlib | Qt, libpng, freetype, OpenImageIO, libtiff, minizip-ng |
| md4c | MIT | Qt |
| HarfBuzz 14.5 | MIT ("Old MIT" variant and MIT) | Qt's `harfbuzz` feature on Windows (vcpkg.json, owner approval 2026-12-03): without it Qt drops private-use characters and the Windows 11 style's icons are blank. Port default-features off, so no FreeType on Windows |
| libb2 (BLAKE2) | CC0-1.0 | Qt (macOS, Linux) |
| OpenGL-Registry / EGL-Registry headers | Apache-2 / MIT | Qt (headers only) |
| FreeType | FTL (BSD-style; chosen over its GPL-2 option) | Qt (Linux) |
| Fontconfig | MIT-style (HPND) | Qt (Linux) |
| Expat | MIT (vcpkg: MIT AND CC0-1.0) | Fontconfig (Linux), OpenColorIO |
| brotli | MIT | FreeType (Linux) |
| bzip2 | bzip2 (BSD-style) | FreeType (Linux) |
| libpng | libpng-2.0 (zlib-style) | FreeType (Linux) |
| libuuid (vcpkg port) | BSD-3 | Fontconfig (Linux) |
| libpng | libpng-2.0 (zlib-style) | Qt's `png` feature, required by `qttools[linguist]` (all platforms where vcpkg builds Qt) |
| glslang | BSD-3 / BSD-2 / MIT (no Bison-generated code) | shaderc (build-time compiler only) |
| OpenEXR 3.4 | BSD-3 | OpenImageIO (EXR files) |
| Imath 3.2 | BSD-3 | OpenImageIO, OpenEXR, OpenColorIO (half floats, vectors) |
| OpenJPH 0.32 | BSD-2 | OpenEXR (its HTJ2K compression) |
| libdeflate 1.26 | MIT | OpenEXR |
| libtiff 4.7 | libtiff (BSD-style) | OpenImageIO; features `jpeg` and `zip` only |
| libpng 1.6 | libpng-2.0 (zlib-style) | OpenImageIO (PNG files) |
| libjpeg-turbo 3.2 | BSD-3 AND IJG | OpenImageIO, libtiff |
| libspng 0.7 | BSD-2 AND libpng-2.0 | libjpeg-turbo (a dependency of the vcpkg port) |
| robin-map 1.4 | MIT | OpenImageIO (header-only) |
| OpenColorIO 2.5 | BSD-3 | OpenImageIO: the vcpkg port at our baseline requires it whatever its features; Cumadh calls none of it (colour spaces are only tagged, ADR-015) |
| yaml-cpp 0.9 | MIT | OpenColorIO |
| pystring 1.2 | BSD-3 | OpenColorIO |
| minizip-ng 4.1 | Zlib | OpenColorIO; feature `zlib` only. Also used directly (the `.cumadh` container, above) |
| sse2neon | MIT | OpenColorIO (arm64 only: macOS on Apple Silicon) |
| SPIRV-Tools | Apache-2 | shaderc (build-time compiler only) |
| SPIRV-Headers | MIT | glslang, SPIRV-Tools (headers) |

None of the image libraries is GPL or LGPL: OpenImageIO's optional GPL-capable pieces
(libraw's demosaic packs, ffmpeg) are port features Cumadh leaves off.

Build-time host tools that vcpkg runs but that are never linked into Cumadh: gperf (GPL-3,
generates Fontconfig source on Linux), Meson, Ninja, CMake, Strawberry Perl (Windows),
glslc (shaderc), the Qt Linguist tools, WiX, linuxdeploy and Apple's signing and
notarisation tools (see the table above).
The official prebuilt Qt used in CI bundles its own ICU (Unicode licence) on Linux.

## 6. Open questions (promote to ADRs in `ARCHITECTURE.md` §9 as they resolve)

- Compute-shader brush evaluation vs CPU: CPU first (deterministic, testable); GPU is
  a post-MVP optimisation.
- Ptex in MVP (parity) or deferred (complexity): currently M4 "should".
- Python scripting API via pybind11: post-MVP, but keep `core` bindable (no Qt types).
- DynaMesh-style voxel remesh: post-MVP; OpenVDB is Apache-2 if needed.
