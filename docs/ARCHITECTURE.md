# ARCHITECTURE.md — Cumadh

Module layout, data model, threading and rendering design. Keep in sync with the
code; ADRs at the end record changes.

## 1. Layering

```
┌──────────────────────────────────────────────────────────┐
│ app/        Qt UI · docks · viewport widget · hotkeys    │  Qt
├──────────────────────────────────────────────────────────┤
│ render/     scene renderer · materials · picking         │  Vulkan via gpu/
│ gpu/        RHI (device, buffers, pipelines, sync)       │
├──────────────────────────────────────────────────────────┤
│ sculpt/  paint/  bake/  remesh/  uv/   (engines)         │  no Qt, no Vulkan
├──────────────────────────────────────────────────────────┤
│ core/       mesh · multires · layers · undo · math · io  │  no Qt, no Vulkan
├──────────────────────────────────────────────────────────┤
│ platform/   OS specifics behind interfaces               │
└──────────────────────────────────────────────────────────┘
```

Dependencies point downward only. `core` and the engines are separate CMake targets
that link neither Qt nor Vulkan; a `cumadh_headless` test executable proves it.

## 2. Core data model

### 2.1 `Mesh`
```
struct Mesh {
  std::vector<vec3>   positions;
  std::vector<Face>   faces;        // polygon, triangulated on upload
  Adjacency           adj;          // v→faces, v→verts, edge table (rebuilt on topology change)
  std::vector<vec2>   uv;  // per face-corner
  Attributes          attrs;        // named per-vertex / per-corner arrays
};
```

### 2.2 `MultiresMesh`
```
struct Level {
  uint32_t                index;          // 0 = base
  std::vector<vec3>       smoothed;       // Catmull-Clark position from level below
  std::vector<vec3>       final;          // smoothed + Σ visible layer offsets (cached)
  std::vector<SculptLayer> layers;
  TangentFrames           frames;         // per-vertex, derived from `smoothed`
  Bvh                     bvh;            // refined from base BVH
  DirtyFlags              dirty;
};
struct SculptLayer {
  std::string name; float opacity; bool visible, locked;
  std::vector<vec3> offset;              // in `frames` (tangent space)  — PRD D7
};
```
Rebuild rule: editing level *n* invalidates `smoothed` for levels > *n*; `final` is
recomputed lazily per BVH node. Layer offsets at higher levels are *not* touched, which
is what makes detail survive lower-level edits. As built (ADR-008): `final` is the level
mesh's positions, the implicit base layer's offsets are `detail`, and `SceneObject::mesh`
is a `MultiresMesh` (`core/multires/multires_mesh.h`). As built (ADR-009): `bvh` is the
base faces' BVH cut for the level (`core/bvh/level_bvh.h`), kept for the shown level
only; `dirty` is a flag per BVH leaf (for the GPU) and, per edited level, a flag per
base face (for re-smoothing, which recomputes only the region an edit can reach). As built
(ADR-013): `layers` is a `LayerStack` per level above the base (`core/multires/
sculpt_layers.h`), `detail` is the level's base detail beside it, offsets are stored in
64-vertex blocks, and `final` is `smoothed + frame * (detail + Σ visible opacity * offset)`
summed bottom layer first (`levelFinal`); layer operations are undo commands
(`core/undo/layer_commands.h`).

### 2.3 `Freeze` (mask)
Per-level `std::vector<float>` in [0,1]; brushes multiply weight by `1 − freeze`.
As built (ADR-014): the array is `Mesh::freeze` of each level's mesh (empty until
something is frozen), so it travels with its level through every level operation; a new
level inherits the level below's mask linearly; fully frozen vertices are also left out
of every write (`sculpt/frozen_filter.h`), so they move exactly 0.0.

### 2.4 `Scene`
Objects (each a `MultiresMesh` + materials + paint layers), cameras, lights, bookmarks,
stamps/stencils libraries, brush presets. Serialises to `.cumadh`.

### 2.5 Undo
Command pattern with **delta records**: a stroke stores (level, node id, vertex ids,
old offsets) for touched nodes only. Memory-capped ring; oldest entries coalesced.
Topology-changing ops (subdivide, remesh) store full snapshots.
As built (ADR-010, `core/undo/`): no BVH node ids yet (a stroke delta lists its vertices
and the caller maps them to nodes); level operations keep what they remove instead of a
copy of the whole mesh. A remesh (ADR-024, `remesh/remesh_command.h`) keeps the whole
multires mesh it replaces and swaps it back on undo.

## 3. Stroke pipeline

```
QTabletEvent ──► InputRecorder (UI thread) ──► StrokeQueue
                                                   │
                       StrokeWorker (worker thread) ▼
   smooth(steady) ─► resample(spacing) ─► for each dab:
        hit = bvh.raycast(dab.ray)            // active level
        verts = bvh.gather(hit, radius)
        w[v] = falloffLUT[d/r] * stamp(uv) * pressureCurve(p) * (1 - freeze[v])
        op->apply(level, verts, w, dab)       // Sculpt/Grab/…
        mark dirty(nodes)
                                                   │
   GpuUploader (render thread) ◄───────────────────┘  partial buffer updates
```

- The worker owns the mesh during a stroke; the UI thread never writes vertices.
- `Grab`-class brushes latch the vertex set on stroke start (Mudbox behaviour).
- Symmetry duplicates dabs (axis mirror) or vertex sets (topological).
  As built (ADR-012): `sculpt/symmetric_dabs.h` takes every dab while symmetry is on;
  world, local and tangent mirror the dab, topological the vertex set through
  `core/mesh/topological_mirror.h`; both sides are one write and one undo entry.

As built (ADR-011, M2 slice 5): the UI thread's `app/stroke_controller.h` reads the
samples `PointerInputRecorder` records and queues a stroke's samples (press to release)
for `sculpt::StrokeWorker` (`sculpt/stroke_worker.h`, Qt-free). The worker drains the
queue in batches and runs `sculpt::StrokeEngine` (`sculpt/stroke_engine.h`): sampler,
ray through the dab's pixel from the camera snapshot taken at the press, BVH ray cast
and gather, falloff LUT x strength x pressure x (1 − freeze), `DabRegion` (average
normal, neighbour means from the leaves around the dab), the operator,
`StrokeRecorder::recordBefore`, `setPositions`. After each batch the dirtied leaves
become one `VertexPatch` for the render thread. Freeze (ADR-014) multiplies the weights
and removes fully frozen vertices from the write; a Freeze brush stroke runs through
`sculpt::FreezeStroke` instead of the engine and writes the mask.
Steady stroke and smoothing run inside the sampler (their UI is the next slice).

## 4. Brush operators

```
class BrushOp {
 public:
  virtual void begin(StrokeCtx&) {}
  virtual void apply(Level&, Span<uint32_t> verts, Span<float> w, const Dab&) = 0;
  virtual void end(StrokeCtx&) {}
  virtual bool latchesVertices() const { return false; }  // Grab, Smear
};
```
Each operator lives in its own file under `sculpt/ops/` and references the parity
spec section it implements. Parameters are a `BrushPreset` (JSON-serialisable).
As built (`sculpt/ops/brush_op.h`): `apply(const BrushInput&, span<Vec3> positions)`
computes new positions and never writes the level; the stroke engine records them for
undo and writes them through `MultiresMesh::setPositions`, the one write path that
keeps offsets, dirty leaves and re-smoothing right. All 17 PRD M2 brushes exist (Sculpt,
Smooth, Grab in slice 5, the other 14 in slice 6); `defaultBrushPreset` gives each its
§3 defaults. Traits instead of `begin`/`end`: `latchesVertices` (Grab, Smear),
`needsNeighbours`, `needsVertexNormals`, `locksPlane` (Flatten keeps the first dab's
plane), `pressesOnce` (Imprint) and `scatterCount` (Spray: the engine splits each dab
into smaller ones from a splitmix64 generator seeded by the stroke's first dab). Each
dab also carries its area-weighted average position, its plane and the stroke's
direction in world space (`WorldDab`).

## 5. Falloff curves

`FalloffCurve { std::array<vec2, 8> pts; uint8_t n; }` → Catmull-Rom → `LUT256`.
Presets: Mudbox defaults (see `MUDBOX_PARITY.md` §4). The curve editor widget in
`app/` edits the same struct used by sculpt and paint. As built (M2 slice 6):
`app/curve_editor.h` (`CurveEditor`, keyboard-operable, a QAccessible Chart with a
summary) in the Properties panel's Falloff section (`app/properties/falloff_section.h`;
the Falloff panel until UI overhaul S2), which edits the current brush's
falloff and its Strength / Size on Pressure curves (the same type) through the
`StrokeController`; curves are kept per brush for the session.

## 6. Rendering

- **RHI (`gpu/`):** Vulkan 1.3, dynamic rendering, timeline semaphores, one graphics
  queue + one transfer queue. Buffers: per-BVH-node vertex ranges so partial
  `vkCmdCopyBuffer` updates touch only dirty nodes. Descriptor indexing for materials.
  As built (ADR-009): vertex buffers in BVH slot order, a leaf one range of each;
  patches of dirty leaves batched per frame on the render thread, their copies
  recorded at the start of that frame's command buffer (`gpu::Device::recordRegionCopies`
  since ADR-011; `uploadRegions`, a waited submission, before), on the graphics queue
  (no transfer queue yet: a dab's
  patch is a few hundred kilobytes).
- **Renderer (`render/`):** passes: opaque (matcap | PBR), wireframe overlay, freeze
  overlay, stencil overlay (screen-space quad), grid, gizmos, id-buffer for picking.
  SSAO optional pass (built with cavity, ADR-035). As built: matcap, flat or lit
  (PBR: `render::PbrPass`, materials, three lights and image-based lighting, ADR-018) with the freeze overlay (a third vertex stream,
  blue tint and screen-space stripes, ADR-014), wireframe, grid, and the brush cursor ring
  (`render::BrushCursor`, screen space, no depth test; the UI thread places it through
  `VulkanViewport::showBrushCursor` and it travels in the `FrameState`). Material textures:
  one descriptor set per material, a non-uniformly indexed array of sampled images and a
  UDIM tile table (ADR-018).
- **Shaders:** GLSL → SPIR-V at build via `glslc`; hot-reload in debug builds.
- **macOS:** MoltenVK; restrict to features in Vulkan 1.3 core + `VK_KHR_dynamic_rendering`,
  `VK_KHR_timeline_semaphore`, `VK_EXT_descriptor_indexing`. CI validates.

## 7. Threading model

| Thread | Owns |
|---|---|
| UI (Qt main) | Widgets, input recording, undo command dispatch |
| StrokeWorker | Mesh writes during strokes, BVH updates |
| Render | Vulkan command recording, buffer uploads |
| Job pool | Subdivision, baking, remesh, UV — cancellable jobs with progress |

Rule: one writer per mesh at a time; jobs take a mesh lock, strokes are rejected while
a topology job runs.

As built (ADR-011): the job pool is `LevelController`'s worker thread (level builds,
re-smoothing, undo and redo, one job at a time); the StrokeWorker is one thread for the
app. While a stroke is in flight every level command, undo, redo and Import is refused;
while a job runs no stroke starts and Import is refused (a new scene clears the history
the job may be using). The mesh lock is `VulkanViewport::sharedMeshLock()`: the stroke
worker holds it per batch, undo and redo for their whole job, a starting render thread
while it uploads the shown meshes, and UI-thread readers of shown meshes (pivot pick,
framing, the object under a new stroke) try it for 100 ms and skip their work if they
cannot get it. Workers share ownership of the scene and the lock, and the main window
joins them before its children are destroyed (ADR-011 "Lifetime"). A remesh (ADR-024)
runs on a `BackgroundJob` holding the lock only while it copies the source level, and is
applied on the level worker under the lock.

## 8. Project format (`.cumadh`)

Zip container (store, not deflate, for large blobs):
```
manifest.json          schema version, object list, cameras, lights, bookmarks
objects/<id>/base.obj  (or base.bin)
objects/<id>/level<n>/layer<k>.f32   tangent-space offsets
objects/<id>/freeze<n>.f32
objects/<id>/paint/<channel>/<layer>.exr | ptex
presets/brushes/*.json
```
Readers must accept older schema versions (PRD D11).
As built (ADR-020, format version 1): the manifest names every entry; meshes, offsets and
masks are versioned binary blobs (`base.bin`, `level<n>/detail.f32`, `level<n>/layer<k>.f32`,
`freeze<n>.f32`); levels above the base are rebuilt by subdivision on load, not stored;
material, light rig and paint channel metadata are JSON; paint layers are PNG (8/16-bit)
or EXR (float) per UDIM tile; `presets/` is not written yet (M6). Format version 2 (M5,
ADR-025) adds each object's optional `uvControls`: the Auto UV protect, attract and seam
masks, and since ADR-034 density (`uv_<mask>.f32`, MASK blobs over the base's vertices; a v2
reader skips a mask key it does not know); version 1 files read as before.
Since M6 (ADR-028) an older file's manifest is upgraded by an explicit chain of steps
(`io/project/project_migrate.h`), oldest first, before anything else is read; autosaves are
ordinary `.cumadh` files written by the same writer.

## 9. Architecture Decision Records

| ADR | Date | Decision |
|---|---|---|
| ADR-001 | 2026-09-26 | Indexed mesh + adjacency instead of half-edge for MVP |
| ADR-002 | 2026-09-26 | CPU brush evaluation; GPU compute deferred |
| ADR-003 | 2026-09-26 | Vulkan + MoltenVK over bgfx/wgpu |
| ADR-004 | 2026-09-26 | Layer offsets in tangent frame of smoothed level position |
| ADR-005 | 2026-09-27 | RHI on a Qt-created device: VMA for memory, function pointers loaded at run time, no Vulkan loader linked |
| ADR-006 | 2026-09-28 | Viewport renders on its own thread (plain `QWindow`, own device and swapchain); supersedes ADR-005's use of `QVulkanWindow` |
| ADR-007 | 2026-09-28 | Import yields a `Scene` of named objects, one GPU buffer set and draw per object; FBX separate by default, combining is an option |
| ADR-008 | 2026-09-29 | Multires levels refined one step at a time by OpenSubdiv Far; per-level detail stored as offsets in an edge-anchored tangent frame of the smoothed position; memory estimate from element counts guards adding levels |
| ADR-009 | 2026-09-30 | One BVH over base faces (implicit median split), cut per level; level vertices keep OpenSubdiv's numbering and reach the GPU in "slot" order (by owning base face), so a BVH leaf is one buffer range; dirty leaves are patched per frame; stale levels re-smooth only where an edit reaches, bit-identical to a full re-smooth |
| ADR-010 | 2026-09-30 | Undo stores stroke deltas as the touched vertices' offsets (finals only on the base) with finals kept derived from offsets; level operations keep what they remove; stepping levels is not undoable; memory cap merges or drops the oldest entries |
| ADR-011 | 2026-09-30 | Strokes run on one Qt-free StrokeWorker thread fed by a queue the UI thread fills; one patch per drained batch goes straight to the render thread; the worker is the meshes' only writer from press until its undo record is back on the UI thread, and a mesh lock guards UI reads meanwhile; undo and redo run as worker jobs on a command the history lends them; workers share ownership of the scene and the lock, and the window joins them before its children die (review fixes 2026-09-30) |
| ADR-012 | 2026-09-30 | Symmetry: world/local mirrors duplicate the dab across a plane, tangent duplicates it through the surface, topological duplicates its vertex set through a mirror map built from topology alone (flood from a centre-line edge, propagated to levels through the Catmull-Clark child layout); overlapping copies share the dab (each 1 / (1 + overlap), summed where both reach; amended 2026-10-10, was the nearer copy); both sides are one write and one undo entry |
| ADR-013 | 2026-09-30 | Sculpt layers: a stack per level above the base, beside the level's base detail; offsets in the level's tangent frames stored in 64-vertex blocks allocated on write; final = smoothed + frame * (detail + visible layers x opacity, bottom first, zero offsets skipped); brush writes land where aimed (the change divided by the opacity); every layer operation an undo command that recomputes only the vertices its layers touch, run on the level worker with its patch built there |
| ADR-014 | 2026-10-01 | Freeze mask: a dense float per vertex per level on the level's `Mesh` (empty until used), carried up to finer levels linearly; every brush scales its weight by 1 − freeze; shown as a blue tinted, striped overlay with adjustable opacity |
| ADR-015 | 2026-10-02 | Image files through OpenImageIO, linked by `cumadh_io` alone (a link-graph check and a source scan keep it out of core and the engines); images travel as a core `Image` value (1-4 channels of 8-bit, 16-bit or float samples, a linear/sRGB tag); samples pass through unconverted; UDIM tiles 1001 + u + 10 v named by `<UDIM>` |
| ADR-016 | 2026-10-02 | Map extraction bakes against the smoothed target (Catmull-Clark to the source level, Mudbox's "Smooth Target Model") in MikkTSpace frames; the source point is found by the subdivision correspondence (same triangle, same barycentric weights) whenever the source has the subdivided target's topology, else by ray casting along the interpolated normal within the search distance with Mudbox's Closest / Furthest outside / Furthest inside choices; texels sampled n x n with conservative coverage per UDIM tile; deterministic for any thread count |
| ADR-017 | 2026-10-02 | Vector displacement stores S - P (32-bit float, midlevel 0, scale 1); Absolute Tangent (default) in the orthonormalised MikkTSpace frame with red along the tangent, green along the normal, blue along the signed bitangent, as Blender Cycles' Vector Displacement node and Arnold's vector_map (order XZY) read it; Relative Tangent in the scale-relative UV frame (Cumadh's own, for stamps and layers); Object; World through the object's transform |
| ADR-018 | 2026-10-02 | Materials keep Mudbox's channels (constant or texture, UDIM) and are shaded as spec/gloss GGX (glTF's spec/gloss formulas; metal/rough by conversion); linear shading, exposure, PBR Neutral tone mapping; three camera-relative lights plus an equirect environment prepared on the CPU (SH9 irradiance, GGX-prefiltered mips, split-sum table); one descriptor set per material with a non-uniformly indexed image array and a UDIM tile table; meshes with UVs drawn with display vertices (slots, then seam extras sorted by source slot, so patches stay ranges); MikkTSpace-convention tangents through a `TangentGenerator` interface |
| ADR-019 | 2026-10-02 | Paint layers per channel stack, each a sparse texture of 64 x 64 tiles per UDIM tile (format per channel: colour 8-bit sRGB, Bump float, Normal 16-bit, alpha last as coverage); W3C blend modes on linear values with an incremental per-tile composite; dabs rasterise the UV triangles of the faces their world sphere reaches, tile by tile on the stroke worker's pool, with padding into uncovered gutter texels; capped brushes rebuild texels from the stroke's start through a max mask, the Airbrush accumulates; undo keeps whole before/after tiles |
| ADR-020 | 2026-10-02 | `.cumadh` v1: a zip (minizip-ng, in `cumadh_io` only; JSON deflated, blobs and images stored) of a versioned manifest, versioned little-endian blobs (base mesh, 64-vertex offset blocks for base detail and sculpt layers, freeze masks), material and light rig JSON and paint layers as PNG/EXR per UDIM tile; levels rebuilt by subdivision on load with their offsets put back (finals bit for bit, a hash to notice otherwise); newer versions refused, damaged files refused by entry; written via a temp file and rename; paint read from and adopted by `PaintController`, its one owner (amended at the m4 merge); reading bounded by a memory budget estimated from the manifest before any level is built, and nothing sized from the archive alone (amended 2026-10-03) |
| ADR-021 | 2026-10-02 | FBX export through Cumadh's own binary FBX 7.4 writer (geometry, UVs, Phong material, textures; checked by ufbx and a scripted Blender import), not Assimp; OBJ export with an MTL; export writes the shown or a chosen level, copies textures, paint composites (and layers) per UDIM tile, and sculpt layers flattened or one mesh file per layer |
| ADR-022 | 2026-10-02 | Paint textures on the GPU change in place: one image per painted UDIM tile, made all zero, then written only by patches of the changed 64 x 64 blocks with their mip texels, computed on the CPU exactly as a full upload computes them, recorded into the next frame through the slot's staging buffer and applied in the order they were made |
| ADR-023 | 2026-10-02 | GPU texture painting (amends ADR-002 for paint, ADR-019's display and ADR-022's patches on GPU-mode channels): the stroke worker keeps the CPU front half (sampler, ray cast, faces, binned UV triangles, op and alpha frames) and posts each batch as a job; the render thread runs compute passes over 64 x 64 texel tiles in a per-channel tile pool (a cache of the CPU tiles), composites, writes the display's blocks and mips, and reads back at pen-up; CPU tiles stay authoritative between strokes, undo/save/export unchanged; GPU within 1 LSB of the CPU reference, deterministic per device; CPU path kept for tests and as fallback; one GPU memory ledger for tile pools, masks and pyramids, kept by the caches and the engine alike, and MoltenVK's fast math off (amended 2026-10-03) |
| ADR-024 | 2026-10-03 | Remesh: QuadriFlow vendored without Boost, `exit()` or minisat (BSD-3-Clause-LBNL; a two-step max flow, SimplicialLLT, OpenMP), behind `cumadh_remesh` with field constraints as the guide-curve hook; symmetry by cutting, remeshing one half and welding its mirror; the frozen region's smoothed border as feature edges and line constraints; curvature-driven adaptive density; reprojection level by level through the bake's ray casting correspondence; sculpt layers flattened, the freeze mask carried, paint taken off with the old mesh; one undoable whole-mesh swap; a cancellable background job. Amended 2026-10-03: a source over 40 triangles per target quad is decimated to 10 per quad before QuadriFlow (reprojection samples the full source). Amended 2026-12-03 (rework R2): over 10 per quad is decimated; each piece remeshed on its own (its area's share, at least 200 quads, retried finer or kept as triangles) and reprojected from its own source piece; each level vertex searches only near its parents' found points on facing triangles, then a spike guard; (rework R3) the base cage fitted so its limit surface lies on the source; (rework R4) adaptive density from curvature and thinness, on by default; (rework R6) seed retries kept by fitted folds and limit-surface distance (dropped, then restored), a short piece's retry kept at no more than 1.25 times its share while one that size is usable, QuadriFlow's slope walk bounded |
| ADR-025 | 2026-10-03 | Auto UV: UVs stay per corner of the base, every level's derived by subdivision (`MultiresMesh::setBaseUvs`); xatlas vendored with a light fork (polygons kept whole, per-edge seam costs, forced seams); two passes (charts, then xatlas's packer at the densest texel density that fits N UDIM tiles with a margin); symmetry unwraps one half (ADR-012's topological mirror) and mirrors it about each tile's centre line; protect/attract/seams are base-vertex masks painted with the Freeze brush, undoable, stored in `.cumadh` v2; one undoable command, run as a cancellable job; paint is kept (not transferred) after a confirmation |
| ADR-026 | 2026-10-03 | Guide curves: per object, anchored on the base (face, its level-1 child quad, a point in it), so one anchor names a spot on every level and moves with sculpting, used only while the base is the one they were drawn on (a topology hash); drawn and erased on the stroke worker (Ctrl erases, Mirror applies), undoable snapshots; an orange overlay; to the remesher as world polylines on the source level: orientation constraints hard on a half-quad band carried up QuadriFlow's hierarchy and eased out to two quads on the finest level, plus optional density along them (amended 2026-12-03, rework R5: curves resampled and smoothed, constraints only on the levels finer than three quads, eased out from half a quad to two, the shorter of two curves crossing far from 90 degrees giving way); `.cumadh` key `guideCurves` (GUID blob, sized from the manifest) |
| ADR-027 | 2026-10-09 | Windows packaging: an unsigned per-machine MSI built with WiX Toolset 5 from a flat `cmake --install` tree (cumadh.exe, its DLLs found by `RUNTIME_DEPENDENCY_SET`, Qt's two plugins and a `qt.conf`, assets, licence texts); the Visual C++ and OpenMP runtimes app-local via `InstallRequiredSystemLibraries`; one UpgradeCode for ever, a major upgrade every install; Start-menu shortcut and `.cumadh` file type, no custom actions; signing deferred to a release step |
| ADR-028 | 2026-10-09 | Autosave, crash recovery and the migration hook: autosave copies what a `.cumadh` stores out of the scene on the UI thread under the mesh lock (no finals, so no `finalHash`) and writes it on a worker through Save's own entry writer, atomically, into `<data>/autosave/<session>/<scene>/` (last 3 per scene), only when the scene changed since the last copy and differs from its file; a session is a `QLockFile` in `<data>/sessions/`, removed with its autosaves on a clean exit; a later start offers the newest copy of each orphaned scene, marking one whose file was saved since as older than it and deleting nothing unasked except such a marked copy over 30 days old (Recover / Discard of the selected copy after a confirmation / Later, non-modal; amended at the M6 review), opening it as an unsaved, recovered scene; the Windows crash handler writes a minidump to `<data>/crashes/` (POSIX: a text report); the reader upgrades older manifests through an explicit chain of in-memory steps (v1 to v2 first) |
| ADR-029 | 2026-10-09 | macOS and Linux packaging, and no `.mud` import: two notarised DMGs (arm64, x86_64; separate builds, not universal) of a `Cumadh.app` assembled by `cmake --install` (dylibs by `RUNTIME_DEPENDENCY_SET`, install names fixed by Cumadh's own script, the Khronos Vulkan loader and MoltenVK bundled with Cumadh's ICD manifest, `QT_VULKAN_LIB` set by the platform layer), signed inside out with a Developer ID under the hardened runtime with no entitlements; an AppImage of an FHS `cmake --install` tree completed by linuxdeploy, with the system's Vulkan loader; `.mud` import not feasible from public knowledge, an OBJ + image migration path documented instead |
| ADR-031 | 2026-10-10 | A displacement or vector displacement map imported as a sculpt layer: read per corner of the chosen level against the surface it was extracted against (the chosen "made on" level subdivided by Cumadh's Catmull-Clark, UVs as at extraction), from the UDIM tile of the corner's face, bilinear, (value − midpoint) × scale, decoded in ADR-017's spaces in that corner's frame; a vertex on a seam takes the mean of its distinct (UV, tile) corners; the result added as a new layer in the level's own frames (final + d); map tiles read within a 4 GiB budget checked from their headers; one undoable layer command after a cancellable job |
| ADR-032 | 2026-10-10 | Latency-oriented viewport pacing (amends ADR-006's "FIFO, present paces the frames"): MAILBOX presentation where the surface offers it (no tearing, present never blocks), FIFO otherwise, IMMEDIATE never by default; under MAILBOX the render thread paces itself to at most two frame starts per display refresh and draws nothing when nothing changed; one frame in flight while pen input is arriving (two otherwise); the newest patches, paint jobs, camera and cursor latched after the waits, right before recording; `--present-mode` and `--pace-hz` as test switches; `VK_KHR_present_wait` not used (it would help only the FIFO fallback, and MoltenVK lacks it) |
| ADR-034 | 2026-12-02 | Auto UV "few seams" (fix request C-004; amends ADR-025): the default method cuts each piece into one chart along few, cheap seams (a cut graph from a maximum-cost dual spanning tree, a closed piece opened between its two farthest points, then cone cuts at the most squeezed points while they pay) and flattens it with LSCM then ARAP (Eigen SparseLU, `cumadh_uv_solver`); seams cost more on +Z-facing surface ("Keep seams off the front", on), less where attract is painted, more where protect is; a chart that still flips, overlaps or stretches past 1.5 gets xatlas's charts; painted density scales the flattening targets (xatlas charts: whole charts); xatlas's "Charts" stays a choice and is what the PRD M5 must tests; the packer now refuses a packing in which xatlas shrank a chart |
| ADR-035 | 2026-12-03 | Viewport view modes and filters: a third shading mode, Flat (facet normals from screen-space derivatives, the clay colour and key light, in `mesh.frag`); five procedural matcaps (Clay keeps the old bytes); optional screen-space ambient occlusion and cavity, off by default, in every shading mode: with one on, the renderer splits its rendering into two scopes (surfaces, then overlays); the first also writes the interpolated view-space normal to a second colour attachment (A2B10G10R10, averaged by the MSAA resolve), and a compute pass between the scopes reads it and the sample-0 resolved depth (Alchemy-style obscurance; cavity from the normals' divergence over a scene-relative length) into an RGBA16F factor image, which a depth-tested full-screen composite multiplies into the surfaces before the overlays; images made at the first filtered frame and freed when the filters go off or with the targets; with the filters off the frame is recorded exactly as before |
| ADR-036 | 2026-12-09 | macOS viewport surface: the viewport presents to a `CAMetalLayer` of Cumadh's own over Qt's content layer (`platform/viewport_surface.h`), not to Qt's `QMetalLayer`, whose display lock MoltenVK's per-present `setNeedsDisplay` took on the render thread and kept, so the window was never exposed; Windows and Linux keep Qt's surface |

ADR-009 amended 2026-10-02 (M4 slice 1, TD-006): on dense levels BVH leaves are cut below a base face into *cells* (runs of a lower level's face descendants), so a leaf never exceeds 1024 faces.

Amended 2026-10-02 (M4 paint slice; details in each ADR's "Amended" paragraph): ADR-011 (the stroke worker runs any `WorkerStroke` and ordered jobs; strokes sharing a batch are timed from their own start, TD-009), ADR-015 (the UDIM numbering's one home is `core/image/udim.h`), ADR-016 and ADR-018 (one definition of vertex normals, angle weighted, for display, patches and bake; the viewport's tangents are the bake's MikkTSpace; texture files read off the UI thread; a texture shows over its channel's constant by its alpha), ADR-019 (painting in the app: strokes on the worker, per-batch resolution of capped strokes, an undo record built per batch, layer commands, channel set-up, the paint-to-material channel map).

Add a row and a short section below it whenever a binding decision changes.

### ADR-005: the RHI wraps the device Qt creates

`QVulkanWindow` creates the instance, device, queue and swapchain, and presents. The
RHI (`src/gpu`, Qt-free) wraps those handles in `gpu::Device`, loads every Vulkan entry
point it uses from the `vkGetInstanceProcAddr` Qt hands it (`gpu/vulkan_functions.h`;
built with `VK_NO_PROTOTYPES`, so a direct call does not compile), and allocates through
the Vulkan Memory Allocator (MIT). Rendering uses Vulkan 1.3 dynamic rendering and
synchronization2 into the renderer's own 4x MSAA colour and depth targets, resolved into
Qt's swapchain image. The camera (`core/scene/camera.h`) is Qt- and Vulkan-free and uses
reversed depth (near = 1). Consequence: Qt owns frame pacing and presentation; if that
ever limits us (present modes, frames in flight, a render thread), replacing
`QVulkanWindow` touches `src/app/viewport` only. *Superseded in part by ADR-006:* Qt
still creates the instance and the window surface, but the device, swapchain and
presentation are now Cumadh's own, on the render thread.

### ADR-006: a dedicated render thread for the viewport

**Status: accepted and implemented (2026-09-28).** Rendering ran on the Qt UI thread because
`QVulkanWindow` drives its renderer there (TD-002), where §7 plans a render thread. A
render thread means replacing `QVulkanWindow` with a plain `QWindow`
(`surfaceType() == VulkanSurface`) and our own device, swapchain and present in
`src/gpu`, driven from a `std::thread`.

Decision rule, fixed before any measurement. **Implement** if all hold, else **stay** on
the UI thread and take M2's stroke worker + upload queue to a GUI-thread renderer:
- (a) the change stays in `src/gpu`, `src/render`, `src/app/viewport` and the
  smoke/bench harnesses, with core APIs changed only additively;
- (b) swapchain create/recreate on resize, minimise (zero size) and surface loss has a
  clear ownership model in which only the render thread touches Vulkan objects after
  initialisation;
- (c) `--smoke`, `--smoke-render`, `--smoke-nav`, `--smoke-tablet` and `--bench-render`
  keep working with harness-only changes;
- (d) the estimate is at most about 1500 changed lines.

Spike findings against the rule (all held, so the thread was built):
- (a) Changed: `src/gpu` (additive: `Device::createForSurface`, `Device::queue()`,
  `gpu::Swapchain`, more entries in the function tables), `src/app/viewport`
  (`RenderThread`, `VulkanViewport` now a `QWindow`; the `QVulkanWindowRenderer` bridge
  deleted), one comment in `src/render`, and the harnesses (`bench_render`, the
  validation filter). No core API changed.
- (b) Ownership: after `QVulkanInstance::surfaceForWindow` on the UI thread, only the
  render thread calls Vulkan. It creates the device on the surface, owns the swapchain,
  command buffers, fences, semaphores, timestamps and renderer, and destroys them in
  order when it stops. Resize: the UI thread passes the size in pixels; before every
  frame the thread compares it and the surface's current extent with the swapchain and
  rebuilds (after `vkDeviceWaitIdle`), also after an out-of-date or suboptimal
  acquire/present. Minimise: a zero extent frees the images and draws nothing until the
  next resize or expose. Surface or device loss: the thread reports it (`renderError`),
  tears everything down and stops; the surface belongs to Qt, so it cannot be rebuilt
  on it. `SurfaceAboutToBeDestroyed` and the viewport's destructor join the thread
  before Qt destroys the surface.
- (c) Every smoke test and the benchmark pass with harness-only changes: the viewport
  keeps `requestUpdate()`, `framePresented`, `requestReadback()`/`takeReadback()`,
  `supportsGrab()`, `physicalDeviceProperties()` and `colorFormat()`.
- (d) Estimated about 1300 lines; the result is 1571 added and 493 removed in `src`
  (net +1078), of which about 300 are the deleted bridge and 150 the benchmark's
  off-screen phase moved onto the render thread.

The seam for M2: the UI thread hands state over under a lock (latest wins) and queues
jobs with `RenderThread::post()` / `call()`, which run on the render thread between
frames with the device and renderer. Mesh uploads go through it now; M2's partial
uploads of dirty BVH nodes (§3 "GpuUploader") are meant to be posted the same way. The
render thread never waits for the UI thread, so the UI thread may wait for it (upload
results, shutdown) without deadlock; this is the same arrangement as Qt Quick's threaded
render loop. Present mode stays FIFO, and present paces the frames.

Review fixes (2026-09-29):
- **Bounded waits.** The UI thread never waits for the render thread for more than
  `RenderThread::kDefaultWait` (10 s) unless the thread is making progress. `call()`
  gives up on a job that has not *started* by then: the job is cancelled (it will never
  run) and the caller gets `false`, which `setScene` reports as "the 3D viewport is not
  responding" while keeping the previous scene (its buffers were never touched). A job
  that has started is waited for to the end, because it may refer to the caller's
  variables. `stop()` gives the thread 10 s to finish; if it does not, it is stuck in the
  driver (a fence wait or a present that never returns). *Fail safe* then means: log
  the error, detach the thread, disarm its callbacks (so it can never call into a
  deleted viewport), leak the `RenderThread` object and with it the device, and mark the
  viewport failed so no second thread starts on that window. The alternatives are
  worse: joining hangs the UI forever (the reported bug), and destroying the device or
  the object under a running thread is undefined behaviour that would crash in the
  driver. The leak costs one device's memory until the process exits, which at
  shutdown is immediate; Qt then destroys the surface and instance under the stuck
  thread, which is invalid usage but only on a device that has already stopped
  answering.
- **Stale reports.** Each thread's `started` / `framePresented` / `failed` reports
  carry the generation the viewport gave it; the viewport bumps the generation when it
  starts or stops a thread and drops reports from an older one (a `started` queued just
  before a join used to mark a stopped viewport as running).
- **Fresh state.** After running jobs, the thread re-reads the frame state before
  drawing, so a frame never pairs a new scene's meshes with the old camera or
  visibility.
- **Stopping during start-up uploads.** `Renderer::setMeshes` asks a stop check before
  each object, so closing the window lands between objects. A single large object
  still uploads to the end; splitting one object's upload is M2 work (TD-001).
- **Transactional scenes.** `VulkanViewport::setScene` uploads first and only then
  makes the scene current, so the Objects panel, framing and picking never act on a
  scene that is not drawn.
- **Unverified platforms.** Present blocking has only been observed on Windows (NVIDIA,
  FIFO). Whether MoltenVK on macOS or a Wayland compositor can block `vkQueuePresentKHR`
  or `vkAcquireNextImageKHR` for an occluded window (the case the bounded waits guard
  against) is unverified; the hands-on Mac check in `docs/STATUS.md` covers macOS.
  All of it is exercised by `cumadh --smoke-render-thread`.

### ADR-007: import yields a scene of objects

**Status: accepted and implemented (2026-09-28, user decision: FBX imports as separate
objects by default, with an option to combine them).** Until then every reader returned
one `Mesh` and FBX merged all its mesh nodes into it.

- Data model: `core/scene/scene.h` holds the M1 subset of §2.4: `Scene` is a list of
  `SceneObject { name, Mesh mesh, visible }`, Qt- and Vulkan-free. Multires levels,
  materials, layers, lock and groups are added to `SceneObject` by the milestones that
  need them; the list itself is what later work (selection, undo, `.cumadh`) builds on,
  which is why this is recorded here.
- Import: `io::importScene(path, ImportOptions)` returns a `SceneReadResult`. FBX gives
  one object per mesh node in depth-first hierarchy order, named after the node and made
  unique with `_02`, `_03` … `_99`, `_100` (two-digit zero-padded below 100, user decision
  2026-09-29; `NameAllocator`: a hash set of taken names and the next suffix
  per base, O(1) per name however many nodes share one; 10 000 in about 0.2 s in debug,
  where scanning the objects per suffix took 66 s for 4 000); OBJ, PLY and STL give one
  object named after the file (OBJ `o`/`g` groups are not split).
  `ImportOptions::combineObjects` merges them with `cumadh::combineObjects` (per-corner UVs
  kept, zero-padded), which refuses a result past 32-bit indices and says whether the
  vertex or the corner count is too large (`indexFit`).
- Rendering: `Renderer::setMeshes` uploads one `GpuMesh` per object in a single
  render-thread job (old buffers freed first); `record` binds the pipeline once and
  issues one indexed draw per visible object. Visibility travels to the render thread as
  a copy in `FrameState`. The render thread reads meshes through aliasing `shared_ptr`s
  into the scene, so a shown scene's object list never changes; a new import replaces
  the whole scene, and only once all of it is on the GPU (ADR-006 review fixes).
- Consequence: framing, picking and the benchmark iterate objects; a scene of hundreds
  of objects (a 743-object Kitbash FBX) costs one draw call each, which was measured at
  710 fps off screen. Instancing and batching are left until a scene needs them.

### ADR-008: multires levels, and the tangent frame their detail lives in

**Status: accepted and implemented (2026-09-29, M2 slice 1).** PRD D6 names OpenSubdiv
for multires and D7 / ADR-004 store detail in the tangent frame of the smoothed
position; this records how, and the frame's exact construction, which every later
layer, bake and export depends on.

- **Representation** (`core/multires/multires_mesh.h`, §2.2). Level 0 is the base mesh.
  Level *k* > 0 keeps per vertex `smoothed` (the Catmull-Clark position computed from
  level *k* − 1's final positions), `frames` (tangent and normal; the bitangent is
  recomputed), `detail` (the offset in that frame: the implicit base layer, beside
  which M3's layer stack adds more arrays) and the final position
  `smoothed + frame.toWorld(detail)`, which is the level mesh's `positions`. Level
  meshes are `shared_ptr<Mesh>`, so a render-thread upload job keeps the one it reads
  alive if the level is deleted meanwhile.
- **Subdivision** (`core/multires/subdivision.cpp`, the only file that includes
  OpenSubdiv). One uniform step per `Far::TopologyRefiner`, built from the level's own
  faces (`TopologyDescriptor`, `fullTopologyInLastLevel` off), positions through
  `PrimvarRefiner::Interpolate` and per-corner UVs, welded into a face-varying channel,
  through `InterpolateFaceVarying`. Rules: Catmull-Clark, `VTX_BOUNDARY_EDGE_AND_CORNER`
  (open borders stay smooth curves, corner vertices stay put), `FVAR_LINEAR_CORNERS_ONLY`
  (UVs smoothed inside islands and along their borders, island corners pinned), no
  creases yet. Refiners are not kept: a refiner costs about 500 bytes per vertex of the
  level below (measured), more than the levels it serves, so re-smoothing rebuilds one
  (release: 1.3 s for levels 2-4, 19.9 s for levels 2-6 of a 10 000-quad base).
- **The tangent frame** (`core/multires/tangent_frame.h`), per vertex of level *k*, from
  its smoothed positions: the normal is the area-weighted (Newell) normal of its faces
  summed in face order; the tangent is the edge to the vertex that follows it in the
  first face (lowest index) that uses it with a non-zero edge, projected off the normal
  and normalised; the bitangent is normal × tangent. A vertex with no faces gets the
  world frame; a tangent that vanishes after projection is replaced by the perpendicular
  built from the world axis least aligned with the normal. Same input, bit-identical
  frames.
  Rejected: world-space offsets (detail would not turn with the surface: a test turns
  level 1 by 90° and expects the level-3 detail to turn with it); UV tangents (MikkTSpace)
  (not every mesh has UVs, and seams split frames); smooth tangent fields or limit-surface
  derivatives (more memory and work for smoothness the offsets do not need: each offset
  is read back only in the frame it was written in). Consequence: frames are not smooth
  from vertex to vertex, so anything that interpolates offsets *between* vertices
  (resampling layers, M5 reprojection) must go through world space.
- **Rebuild rule.** An edit of level *n* (`setPositions`) re-expresses the edited
  offsets in their frames and marks every level above stale; a stale level is re-smoothed
  lowest first when it is shown or built on, and its unchanged `detail` re-applied. Tests
  show detail kept to 1e-4 under rigid and non-rigid lower edits and a level-2 bump
  reaching level 5 with its slope no steeper than the bump's own; nine mutations of the
  implementation (world-space detail, stale frames, no re-smoothing, step-wise
  propagation, boundary and UV rules, frame choice, estimate and budget) each fail them.
- **Memory** (`core/multires/memory_estimate.h`). Catmull-Clark gives the next level's
  counts exactly (V + E + F vertices, 2E + C edges, C faces, 4C corners), and every array
  is sized from them: 84 bytes per vertex above the base plus 8 per corner with UVs; the
  GPU buffers of the shown level; and a transient peak (the refiner, UV welding, the
  upload's largest derived array) fitted to measurements. Adding a level is refused if
  the RAM held now plus the new level and the transient peak, or its GPU buffers, exceed
  the budget (three quarters of RAM and of the largest device-local heap unless
  preferences.ini says otherwise), with the estimate in the message. Measured (release,
  Windows): 10 000-quad torus to level 6 (40 960 000 quads), process memory +0.19 %
  retained and +0.08 % at the peak against the estimate.
- **Threads** (§7, ADR-006). The app's level commands (`app/level_controller.h`) build
  levels and re-smooth on a worker thread (only levels above the shown one, which nothing
  else reads, are written there; the new level is appended on the UI thread), then
  upload through a render-thread job (`VulkanViewport::showLevel`,
  `Renderer::replaceMesh`) and switch the active level once it is on the GPU. The UI
  never waits for either; the viewport draws no frames while a level uploads (0.2 s for
  3 M triangles in release).
- **Not yet:** creases, "Recompute subdivision" (MUDBOX_PARITY §7), levels in `.cumadh`
  (M6). (Per-BVH-node partial uploads came with ADR-009, undoable level operations
  with ADR-010.)

### ADR-009: a BVH over base faces, slot order on the GPU, local re-smoothing

**Status: accepted and implemented (2026-09-30, M2 slice 3).** PRD M2 needs a brush to
edit a few thousand vertices of a 5-40 M-face level within 16 ms (PRD §5): a spatial
index for picking and gathering (§3), and updates that touch only the changed parts of
the CPU levels and of the GPU buffers (§2.2, §6). How the index is laid out and how
level vertices map to GPU memory is hard to reverse: the buffer layout, the patch
format, the dirty flags and the render thread's upload path all depend on it.

- **Hierarchy** (`core/bvh/base_bvh.h`). One tree over the *base* faces, built once per
  base by recursive median split: each range of faces splits into two equal halves along
  the longest axis of its centroids' box, ties broken by face index, so the order is the
  same on every platform, standard library and thread count (large bases order their
  subtrees on up to 16 threads). The tree is implicit (every split is the middle of its
  range); only the permutation, each face's *rank*, is stored (8 bytes per base face).
  Sculpting refits boxes; it never reorders.
- **Per-level cut** (`core/bvh/level_bvh.h`). OpenSubdiv numbers the children of a face
  consecutively, so the level-*k* faces descended from base face *f* are the run
  `[4^(k-1) f.firstCorner, 4^(k-1) (f.firstCorner + f.cornerCount))`, and those of any
  level-*j* face an aligned run of 4^(k-j). A node is a leaf of level *k* once its faces
  there number at most 1024: large groups of base faces per leaf near the base. *Amended
  2026-10-02 (TD-006):* a base face with more than 1024 faces at a level is cut into
  *cells*, equal runs of the largest power of 4 faces up to 1024 (at level 6 of a quad
  base: the 1024 descendants of each level-1 quad, four cells per base face); below one
  base face the tree halves the cell range. Ownership, slots and leaves are per cell
  (below); the owner's base face, which partial re-smoothing records, is unchanged
  (the lowest cell around a vertex lies in the lowest-ranked base face around it). Before
  the amendment a leaf was never smaller than a base face, 4096 faces at level 6, and a
  dab's patch and normals covered whole such leaves. Faces are never copied or reordered.
- **Vertices, owners and slots.** Level vertices keep OpenSubdiv's numbering (vertex
  children, then face children, then edge children), which the stored detail, the local
  re-smoothing stencils and the base mesh's own order (what import and export see) all
  rely on. Each vertex is *owned* by the lowest-ranked base face whose faces use it, so a
  vertex on a shared base edge or at a base vertex, on the border between leaves,
  belongs to exactly one leaf. (Since the amendment: owned by the lowest-numbered
  *cell*, cells numbered by base-face rank and then face order.) *Slots* sort vertices by
  owner rank, then index (by owner cell since the amendment): every
  node owns one contiguous slot range. The GPU buffers hold vertices in slot order and
  the index buffers refer to slots (`render/gpu_mesh.h`), so a leaf is one range of each
  vertex buffer. Cost: three indices per vertex of the shown level (owner, slot, slot's
  vertex: 12 bytes against the level's own 84), in the memory estimate; the other levels
  free theirs.
- **Neighbours.** Leaves are neighbours when a face of one uses a vertex the other owns,
  or one face uses vertices both own. So a moved vertex changes the boxes of its leaf's
  neighbours (refit) and the normals of the vertices they own, whose faces lie in the
  neighbours' neighbours.
- **Dirty flags and patches.** `MultiresMesh::setPositions` marks the leaves owning the
  moved vertices dirty and refits boxes. The writer turns the dirty leaves into a
  `VertexPatch` (`core/bvh/vertex_patch.h`): positions and normals of those leaves and
  their neighbours, normals summed in face order exactly as a full upload computes them.
  Patches are data, so the render thread never reads a mesh being sculpted (ADR-006):
  `VulkanViewport::markDirty` queues one, and before each frame the render thread merges
  the queued patches per object (newest data per leaf) and copies them in one batch
  (`gpu::Device::uploadRegions`: one `vkCmdCopyBuffer` per buffer, one region per leaf,
  after an execution barrier on earlier vertex reads, since frames in flight still use
  the buffers). A buffer set records the order (`LevelBvh::orderId`) it was uploaded in
  and refuses patches in another (one made before a level switch).
- **Local re-smoothing** (`core/multires/partial_resmooth.h`). An edit of level *e*
  records the base faces owning the moved vertices. What it can change at level *k*:
  Catmull-Clark support (one ring of level-(*j*-1) faces per step) and the frames (one
  ring of level-*j* faces). A coarse face ring is two fine ones, so the reach is
  t_j = 2 (t_(j-1) + 1) + 1 level-*j* face rings from t_e = 0, and crossing a base face
  takes 2^k level-*k* rings: the change stays within ceil(t_k / 2^k) rings of base faces
  around the edited ones, at most 3 from the base and 2 from level 1 up. Inside that
  region the smoothed positions are recomputed by stencils that replicate OpenSubdiv's
  `PrimvarRefiner` weight for weight and in its order (face points; edge points with the
  edge's faces in face order; vertex points with faces and edges counter-clockwise from
  the lowest face, or from the face after the boundary; face weights, edge weights, then
  the vertex weight), and then frames and final positions. A partial update is therefore
  bit-identical to a full one. For that to hold outside the region too, `setPositions`
  stores the position the offset rebuilds (`smoothed + frame * detail`, within an ulp of
  the one asked for), which is what a full re-smooth writes. Regions over half the base,
  and regions with a non-manifold edge or vertex or a face repeating a vertex, re-smooth
  in full.
- **Threads.** Building a level's BVH takes about a second per 40 M vertices, so the
  level controller builds it on its worker (`MultiresMesh::prepareLevel`) before the
  upload, as it already re-smoothed there. Import builds the base's BVH with the scene,
  on the UI thread (TD-001).
- **Measured** (release, RTX 3080 Laptop, 32 GB; `docs/STATUS.md`): a dab of 2 % of the
  bounding box's diagonal on a 5 M-face level, CPU edit plus upload, p50 5.6 ms and p95
  6.1-8.3 ms (budget 16 ms); on a 40 M-face level p95 27 ms, where the normals of whole
  4096-face leaves dominate (TD-006; leaves since cut to 1024 faces, measured in
  docs/STATUS.md M4 slice 1). Re-smoothing levels 2-6 after a level-1 edit takes
  0.044 s instead of 17.9 s.
- **Rejected.** Renumbering each level's vertices into leaf order: it breaks the child
  numbering that stored detail and the stencils rely on, and would need a stored map per
  level anyway. OpenSubdiv stencil tables for the partial path: about 60 bytes per vertex
  to keep, or a refiner per update, which is where the time went. A SAH split: it speeds
  up tracing, which is not the bottleneck; the median split is simple and deterministic.
  Leaves smaller than a base face: deferred as TD-006, then adopted by the 2026-10-02
  amendment (cells). Recomputing normals only one ring around the moved vertices with a
  normals mirror (TD-006's other option): 12 bytes per vertex more, and the upload would
  still copy whole leaves.

### ADR-010: what undo stores, and why it is bit-exact

**Status: accepted and implemented (2026-09-30, M2 undo slice, merged with the stroke pipeline).** PRD M2 requires "Undo
of 200 strokes restores mesh bit-exactly" with a level-aware, memory-capped history
(§2.5). Code: `core/undo/` (in `cumadh_core`, Qt- and Vulkan-free), tests
`tests/core/undo/`.

- **Stroke deltas store offsets.** Per vertex a stroke touched on its level:
  the vertex id and its stored value before and after, which is the final position
  on the base and the tangent-frame `detail` above it (ADR-008). Positions are not enough
  above the base: a level re-derives its finals from `detail` whenever a lower edit
  re-smooths it, and `toLocal(final − smoothed)` does not give back the offset's bits.
  28 bytes per touched vertex. The recorder (`StrokeRecorder`) keeps each vertex's value
  the first time a dab of the stroke reaches it (a bitmap over the level, cleared word by
  word afterwards), sorts by vertex id, and returns a `StrokeDelta` for `UndoStack::push`.
- **Canonical finals.** Above the base a final is stored as `smoothed +
  frame.toWorld(detail)`, what a re-smoothing of the level computes, not as the brush's
  position (which differs by rounding). One mechanism keeps this for every edit:
  `MultiresMesh::setPositions` stores the position the offset rebuilds (ADR-009, which
  local re-smoothing needs too), and undo's `writeStoredValues` uses the same expression
  (`MultiresUndoAccess::canonicalFinal`). The undo branch's own rewrite of the touched
  finals in `StrokeRecorder::endStroke` was removed when the branches merged: it
  repeated what `setPositions` already does. With this invariant a level above the base
  is a pure function of its offsets and the level below, so a re-smoothing never loses
  anything and undo can restore offsets alone. Rejected: storing finals and offsets (twice the memory, and a level re-smoothed
  between the stroke and its undo still would not match); a whole-level snapshot per
  re-smoothing (far too large).
- **Undo writes stored state directly** through `MultiresUndoAccess`, a friend of
  `MultiresMesh`: offsets with their finals recomputed, levels moved out and back, and
  the staleness mark. Written vertices go through `MultiresMesh::verticesWritten`, the
  second half of `setPositions`: the edit is recorded for local re-smoothing (ADR-009),
  and the BVH leaves owning the vertices are marked dirty and refit, so the app patches
  them on the GPU as after a dab. Level restores give back the BVH state too: a level
  put back keeps no BVH unless shown, a stale one re-smooths in full (edits below it while
  it was away were not recorded for it), and undoing "delete lower levels" restores the
  old base's BVH order and rebuilds the shown level's BVH in it. Levels above an undone stroke are
  marked stale and re-smoothed lazily, which reproduces them bit for bit. A level put
  back is marked current only if it was current when taken and everything below it is
  current. "Bit-exact" is checked as: every level's stored offsets as they are, and every
  level's finals, smoothed positions and frames once all levels are up to date (a stale
  level's arrays are placeholders until then); level operations also match raw.
- **Level operations** keep what they remove (ARCHITECTURE §2.5 "full snapshots"): add
  level holds the level while undone, delete highest holds it while deleted, delete lower
  levels holds those levels and the new base's smoothed positions, frames and offsets.
- **Level-aware history.** Stepping levels (Page Up/Down) is not a command, like a camera
  move: MUDBOX_PARITY does not list it as undoable, and recording it would bury
  sculpting under navigation. Undo and redo show the level they concern instead: a stroke
  its level; a level operation the level active before it (undo) or after it (redo).
- **Memory cap.** `UndoStack` counts every recorded command's `byteSize()` (the object
  plus its vector capacities; undone commands included, as they may hold a level).
  The app sets the cap to an eighth of the RAM the platform layer reports
  (`undoBudgetForRam`, `LevelController::kHistoryShareOfRam`); the stack's default of
  1 GiB is left only where the platform cannot tell. What the history holds also counts
  against the budget for a new level (`MultiresMesh::fitsBudget`'s `heldElsewhere`):
  after Delete Highest Level at level 6 the history holds 3.2 GB, which the old guard
  ignored. Chosen over trimming the history or offering to drop it first: the refusal
  says what the history holds, and the user's undo steps are not taken away unasked. After each record, and when the budget is lowered, the oldest applied history
  shrinks until it fits or one entry is left: the two oldest entries merge if they are
  strokes on the same mesh and level whose merge is no larger than the newer one (that
  frees at least what dropping the oldest would, and keeps the oldest state reachable);
  otherwise the oldest entry is dropped. A redo branch is never trimmed. Trimming the
  saved state leaves no state clean.
- **Tests and mutations.** The 200-stroke test (random strokes on random levels with
  level steps, adds and deletes between them, undone and redone as a whole) and the
  level-operation round trips fail under each of: storing finals instead of offsets,
  re-recording a vertex's value on a later dab, `setPositions` storing the brush's
  position instead of the canonical final, not marking
  levels above an undone stroke stale, not restoring the base's offsets after deleting
  lower levels; the stack's tests fail under wrong accounting and merge or drop policy.
- **Threads: the stack is lent, never shared** (review fix B2, 2026-09-30). One thread,
  the UI thread, owns the `UndoStack` and is its only caller. An undo or redo that runs
  on the level worker borrows its command: `beginUndo()` / `beginRedo()` return it and
  mark the stack lent; the worker runs that command's `undo()` or `redo()` and
  `collectChanges()` and nothing else; back on the UI thread `finishStep()` moves the
  index and remeasures. While lent, `push`, `execute`, `undo`, `redo`, a second begin,
  `clear` and `setByteBudget` return false and change nothing. Before, the worker called
  `m_history.undo()` while the UI thread could `clear()` the same stack on Import (the
  review reproduced it). The main window also refuses Import while a job runs; if a
  scene change ever came while a command was lent, the history is cleared when the
  command is settled. Grouping (`CommandGroup`) was never used and was removed: a
  symmetric stroke is one delta (ADR-012). The Edit menu follows the stack's listener.
- **Not yet:** sculpt layers (M3) will need a delta per layer (done in ADR-013: a stroke
  delta names the layer it wrote). Deltas hold vertex ids,
  not BVH node ids: the leaves follow from the vertices (`LevelBvh::leavesOwning`), and
  a level's BVH, unlike its vertex numbering, changes with the base.

### ADR-011: the stroke worker thread, patches straight to the render thread, a mesh lock

**Status: accepted and implemented (2026-09-30, M2 slice 5).** CLAUDE.md requires brush
strokes to be sampled on a worker thread with the UI thread only recording input, and
ARCHITECTURE §7 one writer per mesh. How the threads hand samples, meshes, patches and
undo records to each other is hard to reverse: every brush, symmetry, layers (M3) and
paint (M4) will run inside it.

- **One worker, a queue.** `sculpt::StrokeWorker` (`cumadh_sculpt`, `std::thread`, no Qt)
  owns one thread for the app. The UI thread calls `beginStroke` (mesh, object,
  settings, a copy of the camera), `addSample` per recorded sample (with the viewport
  size and the steady-clock time it arrived) and `endStroke`; each appends to a deque
  under a mutex (a few hundred nanoseconds; pens deliver at most about 1 kHz). The
  worker takes everything queued as one batch, applies it through a
  `sculpt::StrokeEngine`, and builds one `VertexPatch` of the leaves the batch dirtied.
  A slow frame makes the next batch longer; it never blocks input. Strokes queue behind
  each other in order.
- **Patches go straight to the render thread.** The worker calls a `PatchSink`
  (`VulkanViewport::patchSink()`), which posts to `RenderThread::postVertexPatch`
  (thread-safe, and now asks for a frame) under a small gate that follows the render
  thread as it stops and restarts. `VulkanViewport::markDirty` stays UI-only. Each
  patch carries the arrival time of the earliest sample behind it, and the render
  thread records the latency to the submission of the frame that shows it
  (`takePatchLatencies`). The copies are recorded at the start of that frame's own
  command buffer through a staging buffer per frame slot
  (`gpu::Device::recordRegionCopies`), and patches that arrive while the thread waits
  for its fence and swapchain image still go into that frame. The waited submission of
  ADR-009 (`uploadRegions`) queued behind a frame waiting for its image, so every patch
  waited a vsync; it is gone.
- **Ownership and the mesh lock.** From the press until the stroke's `StrokeFinished`
  callback returns, the worker is the mesh's only writer. The undo record returns to the
  UI thread through a queued call and is pushed on the history there
  (`LevelController::recordStroke`); level commands, undo and redo are refused until
  then, and strokes are refused while one of those runs. Undo and redo themselves run
  on the level controller's worker (they may re-smooth levels or build a BVH), holding
  the mesh lock, then patch or re-upload the shown level on the UI thread. The UI thread
  still reads meshes in a few places while another thread may write them (the tumble
  pivot pick, framing, the object under a new stroke): it takes the lock
  (`std::timed_mutex`) with a 100 ms timeout and skips the read if it cannot get it.
  The worker holds it per batch, milliseconds at 5 M faces.
- **Lifetime** (review fix B1, 2026-09-30). The worker held a raw `MultiresMesh*` and
  `std::timed_mutex*`, and the undo job a raw lock pointer, while the viewport owned
  both; Qt destroys a window's children in creation order, the viewport first, so
  quitting right after a stroke freed them under a worker that was still behind (the
  review reproduced it). Now: `StrokeWorker::beginStroke` takes a `shared_ptr` to the
  mesh (aliasing the scene, `VulkanViewport::sharedMesh`) and to the lock
  (`sharedMeshLock`), keeps them until the stroke is handed over, and the outcome keeps
  the mesh its delta points into; the undo job holds the scene and the lock the same
  way. And the order no longer depends on Qt: `MainWindow::stopBackgroundWork` (close,
  destructor, and `main()` after the event loop, before the log is flushed) ends a
  stroke, waits for the worker, records the queued undo entries, joins it, and waits
  for any level job; commands are refused from then on. A finished stroke's record is
  kept only if its mesh is still the one shown. Rejected: joining in the controllers'
  destructors alone (their order is Qt's); a scene-owning object handed around by raw
  pointer (the same bug one level up).
- **Render thread restarts** (review fix F12, 2026-09-30). A render thread that starts
  while a stroke or an undo writes the meshes (the window re-exposed, a surface lost)
  uploads them under the mesh lock (`RenderThread::Setup::meshLock`), waiting for the
  writer but not past a stop request; before, it read them unlocked.
- **A pool for a dab's per-vertex factors** (M3 review B2, 2026-10-02). A stamp or a
  stencil costs about 0.1 µs per vertex (a bilinear lookup, and for the stencil a
  projection), 0.5-0.9 ms per 5 M-face dab on one thread, and the worker fell behind a
  200 Hz pen. The worker owns a `WorkerPool` (`core/math/worker_pool.h`): threads that
  start on the first dab of 2048 vertices or more and then sleep on a condition variable
  between dabs, so no thread is started per dab (`parallelFor` starts its threads per
  call, fine for a layer toggle, not 200 times a second). `DabAlpha::modulate` shares a
  dab's vertices out in chunks; each weight is written from its own vertex alone, so the
  bits do not depend on the threads (goldens unchanged). The engine without a pool
  (tests, fixtures) gives the same bits on one thread.
- **What the worker sees.** The camera is copied at the press (Alt ends a stroke,
  MUDBOX_PARITY §2, so the view cannot change inside one); each sample carries the
  viewport size it was recorded at. Modifiers are read at the press: Ctrl inverts,
  Shift smooths.
- **Rejected.** Dabs on the UI thread (forbidden by CLAUDE.md, and a 5 M-face dab takes
  milliseconds); a patch per dab (the normals of shared neighbour leaves would be
  recomputed once per dab instead of once per batch); a lock-free ring (the mutex costs
  nothing measurable at pen rates and is simpler to reason about); Qt threads and
  signals in the worker (`cumadh_sculpt` must stay Qt-free, PRD D4); letting the UI read
  meshes without a lock (a data race on vectors the worker writes); a reader-writer lock
  per scene object (`Scene` is a plain struct in core; one lock is enough while one
  worker writes).
- **Measured** (release, RTX 3080 Laptop, 5 M faces, 200 Hz synthetic pen, 165 Hz
  panel; docs/STATUS.md M2 slice 5, `cumadh --bench-stroke`): pen sample to patch p95
  8.4-8.7 ms; to the submission of the frame showing it p95 15.3-16.8 ms; on a 60 Hz
  display the second is bounded by FIFO presentation (p95 34 ms).
- **Tested** (review fixes): `tests/sculpt/stroke_worker_test.cpp` (the worker writes
  only under the lock; keeps the mesh and lock alive after the owner drops them; a
  stroke is in progress until its callback returns), `tests/core/undo/
  undo_stack_test.cpp` (a lent stack refuses every change), `cumadh --smoke-concurrency`
  (a stroke, then an undo, held back behind the lock: undo, level commands, strokes and
  Import refused, the undo still bit-exact; a restarted render thread draws nothing
  until the lock is free) and `cumadh --smoke-quit-mid-stroke`, five runs (the event loop
  ends right after a release with the worker behind; no stroke may be in flight when
  the viewport goes). Each fails on a mutant restoring the old behaviour
  (docs/STATUS.md).

**Amended 2026-10-02 (M4 paint slice).** (1) The worker runs any stroke given as a
`sculpt::WorkerStroke` (begin with the worker's pool, add, finish, and flush after each
batch, all under the mesh lock): a paint stroke (`app/paint_stroke_job.h`) rides the same
queue, batching, lock, outcome and undo hand-over as sculpting. (2) `StrokeWorker::run`
queues a job between strokes, run in order with them under the mesh lock and counted as a
stroke for `strokeInProgress()`: what must change paint data on the thread that paints it
(the paint controller's resend after a render-thread start). (3) TD-009: a batch holding
several strokes timed every stroke from the batch's start, so `--bench-stroke`'s worker
time per dab read two to five times its timed phases; each stroke is now timed from the
end of the one before it in the batch (`Strokes that share a batch are timed without
overlap`), and the outcome splits its time into lock wait, sample handling and stroke end.

**Amended 2026-10-03 (M4 review B1, F3).** (1) A job is queued in order with strokes, but
one that reaches the worker while a stroke is open (a render thread restarted mid-stroke and
the paint controller asked for every tile again) waits until that stroke has ended, then runs
with any others in the order they came: a job never changes what an open stroke is using
(before, it ran between two samples and could replace the tile cache a GPU stroke still held).
Test: `A job queued during an open stroke runs after the stroke ends and jobs keep their
order`. (2) Nothing a stroke or job throws leaves the worker thread (an exception there ends
the process): a stroke whose begin, sample or end throws stops taking samples, is still
finished so what it did can be undone, and its `StrokeOutcome::failure` says why; a job's
failure comes through the same callback with `job` set. Every other thread entry point does
the same through `core/math/run_catching.h`: `BackgroundJob` (open, save, export, map
extraction) hands `done` a translated failure, texture loads report an unreadable file, a
render-thread paint job is refused, the BVH builders' threads rethrow on the caller's.

### ADR-012: sculpt symmetry, and the topological mirror

**Status: accepted and implemented (2026-09-30, M2).** PRD M2: "Symmetry: X/Y/Z world,
local, tangent, topological", should: "Topological symmetry works on a mirrored-but-
asymmetric-UV head mesh". MUDBOX_PARITY §3 names the modes (Mirror Off/X/Y/Z/Local/
Tangent/Topological) and §8 the X / Y / Z toggles, without describing them; ARCHITECTURE
§3 says symmetry "duplicates dabs (axis mirror) or vertex sets (topological)". Every
brush runs through it, and the map format is what the remesher's and UV unwrap's
symmetry (M5) will reuse, so the choices are recorded here.

- **Modes** (`sculpt/symmetry.h`). *World X/Y/Z*: the dab's hit point, radius and
  vectors are reflected across the plane through the origin; the copy gathers, weighs
  and runs the brush on its own side (its own region, normal, plane and locked plane).
  *Local X/Y/Z*: the same across the object's plane; objects have no transforms yet
  (import bakes them), so the plane goes through the centre of the object's base bounds,
  taken once per object (`app/symmetry_controller.h`), not per stroke, so sculpting one
  side does not move it. Object transforms will hand the stroke a plane through the
  pivot on the object's axis: `MirrorPlane` is all the engine sees. *Tangent*: the dab
  is carried through the surface: the hit triangle's vertices go through the
  topological map and the same barycentric weights give the mirror point; vectors go
  from the hit triangle's tangent frame to the mirror triangle's with the side axis
  flipped; the copy then gathers by radius on its side. It follows posed models.
  (Mudbox's tangent mirror reads the correspondence from UVs mirrored about U = 0.5;
  Cumadh reads it from topology, so UVs never matter.) *Topological*: no second gather:
  each vertex of the dab's set moves its partner by the same weight and the displacement
  carried into the mirror frame (the same frame pair as Tangent).
- **The topological map** (`core/mesh/topological_mirror.h`). A flood from a centre-line
  edge (a, b): a mirror fixes a and b and swaps the edge's two faces with their winding
  reversed; paired faces (f, f', k) map corner j to corner (k - j) mod n; each edge of a
  paired face pairs the faces across it and its mirror edge. Positions and UVs are never
  read, so shuffled numbering, posing and asymmetric UV seams do not matter. Any
  contradiction (a vertex or face given two partners, unequal corner counts, a border
  meeting an inner edge, non-manifold edges, inconsistent winding) fails the map: the
  mesh is not symmetric or the seed is not on its centre line. Seeds come from a pick
  (the base edge nearest the clicked point) or from auto-detection: edges nearest the
  X, then Y, then Z centre plane of the bounds, tried in order (only the seed choice
  reads positions). Other connected pieces stay unmapped. O(corners).
- **Levels** (`core/multires/mirror_levels.h`). A Catmull-Clark child of mirrored parents
  is mirrored: the child quad of corner j of f mirrors the child of corner (k - j) of f',
  with OpenSubdiv's corner roles (vertex, edge j, face, edge j - 1; LESSON-API-004)
  reversed. The maps of the levels up to the stroke's are derived on first use on the
  stroke worker (one pass per level; a vertex reached twice must get the same partner,
  which checks the layout) and kept with a copy of the base's faces, so a changed base
  is refused rather than mirrored wrongly.
- **Straddling dabs** (`sculpt/symmetric_dabs.h`). Both copies read the positions from
  before the dab. While they overlap they share the dab: each brings 1 / (1 + overlap) of
  its move and a vertex both reach takes the sum of the two, at most as far as one
  full-strength dab moves it (no overshoot for Flatten or Smooth). The overlap is 2 H(d) /
  H(0) - 1, clamped to [0, 1], where H is the brush's stroke cross-section (its falloff
  summed along a line, measured once per stroke) and d each copy's distance from the
  mirror: 1 on the mirror, so a dab there does exactly what it does without symmetry
  (applying both copies in full would double it), and 0 once each copy's stroke is down
  to half its height at the mirror, beyond which the copies are independent and each
  moves its own vertices exactly as before. The sum is order-free, so the halves stay
  mirrored bit for bit.
  *Amended 2026-10-10 (QA: a groove along the mirror).* Until then a vertex both reached
  moved by the nearer copy alone (the mean on the mirror). Each copy's falloff drops
  towards the plane, so a large brush just off it left two ridges with a groove between
  (the plane 3 %, 7 % and 16 % below the ridge for a 60 px brush 6, 10 and 15 px off).
  Shared copies leave one ridge with its top on the plane, 0.98 to 1.05 times as high as
  the stroke alone (`symmetry_test.cpp`). A lens-area overlap was tried first and
  rejected: falloff-blind, it left a stroke half a radius off the plane about 30 % lower than
  alone.
- **One write, one undo entry.** The union of both copies' vertices is recorded
  (`StrokeRecorder::recordBefore`) and written with one `setPositions` per dab, so a
  symmetric stroke is one `StrokeDelta` holding both sides. Latching brushes (Grab,
  Smear) latch each copy's set and normal at the first dab; the mirror copy's pull is
  the reflected (or frame-carried) pull.
- **The engine seam.** `StrokeEngine::applyDab` hands every dab to `SymmetricDabs` when
  symmetry is on, after the engine-level brush rules (Imprint's single press, Spray's
  scatter), so each scattered dab or the one imprint is mirrored whole. Every WorldDab
  field is either recomputed per copy or carried with `mirrorVector`; a new field must
  be given one of the two.
- **Rejected.** Mirroring by nearest position (fails on posed or slightly asymmetric
  meshes, the PRD's head case); UV-based correspondence (fails the PRD's asymmetric-UV
  head); a separate flood per level (41 M-vertex levels, and the propagation is exact);
  applying the copies one after the other (double application on the plane, and the
  second copy would read the first's result); ray-casting a mirrored camera ray (hits
  depend on the view; reflecting the hit point is exact).
- **Tested** (`tests/core/mesh/topological_mirror_test.cpp`,
  `tests/sculpt/symmetry_test.cpp`, `tests/sculpt/symmetry_golden_test.cpp`): a
  procedural head proxy (mirrored in X only, shuffled numbering and corner starts,
  off-centre UV seam and a one-sided UV island, and a posed variant) pairs every vertex
  correctly from a picked and an auto-detected edge; the map propagates to level 2;
  detection fails with a reason on a lopsided sphere; every brush with World X leaves
  the sphere mirrored within 1e-5; the X stroke within 1e-6; a centre-line dab equals
  the unmirrored one; one undo entry restores bit for bit; the golden
  `brush_sculpt_mirror_x.json`. Each was shown to fail on a mutant. Review fixes: the
  straddle test now reaches vertices from both copies off the plane (level 3, a dab
  2 px from it, checked first), so "the primary always wins" fails it; Grab and Smear
  are tested under Topological on the posed head (partners move as far) and under
  Tangent, so a displacement measured from live instead of latched positions fails.
  `LevelMirrors` keeps the base map apart from the levels it derives, so the panel may
  read it while the worker extends the levels.

### ADR-013: sculpt layers, per level, in sparse blocks beside the base detail

**Status: accepted and implemented (2026-09-30, M3 slice 1).** PRD D7 ("Layers store
offsets in the tangent frame of the level below"), PRD M3 (layers per level: create,
delete, duplicate, merge, opacity, mute, lock; "10 layers at level 5 on a 5 M mesh:
toggling visibility < 100 ms"; "Editing level 1 with a layer at level 5 preserves the
layer's detail") and MUDBOX_PARITY §7. Every later M3 and M4 feature (freeze, stamps,
bake, "Displacement Map → Sculpt Layer", export per layer) reads this representation.

- **Representation** (`core/multires/sculpt_layers.h`). Each level above the base keeps a
  `LayerStack`: layers bottom first, each `SculptLayer { id, name, opacity (-1 to 1,
  §7 "negative inverts"), visible, locked, SparseOffsets }`, and the id the next layer
  gets. ADR-008's `detail` stays: it is the level's *base detail*, what sculpting with no
  layer writes. Ids are unique per level and restored by undo, so a redo recreates the
  same ids.
- **The final position** is `smoothed + frame.toWorld(total)` with `total = detail`, then
  `+ opacity * offset` for each visible layer, bottom first, skipping a layer wherever its
  offset is exactly zero (`layeredOffset`, `levelFinal`). It is the one expression full
  and partial re-smoothing, `setPositions` and undo evaluate, so ADR-010's canonical-final
  rule holds with layers. Skipping zero offsets makes the bits independent of storage (a
  block undo wrote back to zero adds nothing, like one never written) and bounds a
  layer's influence to its non-zero vertices, which is what a toggle recomputes. Without
  layers the expression is M2's, bit for bit (the brush goldens are unchanged).
- **Base detail, not a "Base" layer, but a Base row.** The base detail has no opacity,
  mute or lock and cannot be deleted or moved, as in Mudbox (§7 lists no such layer;
  sculpting with no layer selected edits the level). The Layers panel lists it as a
  "Base (no layer)" row at the bottom, the default choice, because choosing "no layer"
  from the keyboard needs something to choose, and the panel then always says where
  strokes go (.claude/rules/accessibility.md: no hidden state).
- **Writes** (`MultiresMesh::setPositions(level, vertices, positions, layer)`). The total
  the new position asks for, minus the current total, divided by the layer's opacity,
  is added to the layer's offset: the vertex lands where the brush aimed at any opacity
  (Grab stays under the cursor, Flatten reaches its plane). The base detail takes the
  asked total minus the layers (exactly the asked total without layers). Refused, with
  nothing written: a locked, hidden or missing layer, an opacity below 1 % in magnitude
  (the division would store a hundred times the stroke), and any layer on level 0.
  Whether Mudbox scales strokes on a faded layer instead is not in MUDBOX_PARITY (open
  question).
- **Storage: sparse blocks.** `SparseOffsets` keeps a 4-byte slot per 64 consecutive
  vertices and allocates a block (768 bytes, its own allocation, so growth never doubles
  a large array) on its first write. An untouched layer at 5 M vertices costs 0.3 MB; a
  fully written one about 13 bytes per vertex against a dense array's 12. The benchmark's
  10 layers of 750 k vertices each at level 5 of 5 M faces hold 99 MB, where dense arrays
  would take 602 MB (4.9 GB at 41 M). Vertex numbering follows OpenSubdiv's (children of
  vertices, faces, edges; ADR-009), which is local enough that a dab's vertices fall in a
  few dozen blocks. Rejected: dense arrays (above); hash maps per vertex (several times
  the memory per written vertex, and slow to sum); blocks per BVH leaf (leaves exist only
  for the shown level and change with the base, a layer outlives both).
- **The leaves a layer touches are derived, not stored.** A toggle takes the layer's
  non-zero vertices from its blocks and the level's BVH maps them to leaves
  (`leavesOwning`, now a flag per leaf rather than a sorted list per vertex). A stored leaf
  list per layer would go stale whenever the BVH is rebuilt (the level shown again,
  Delete Lower Levels).
- **Operations** (`core/undo/layer_commands.h`): Add (on top), Delete, Duplicate (above,
  "name copy"), Move up/down, Merge Down (into the layer below: `lower.opacity * lower +
  upper.opacity * upper` at opacity 1, both visible and unlocked, the finals changing only
  in the last bit where the sum regroups; into the base detail when the layer is the
  bottom one, the finals keeping every bit), and properties (opacity, visibility, lock,
  name). Each is a command that keeps what it removes, recomputes exactly the vertices
  whose total may change (`MultiresUndoAccess::refreshFinals`: those where a changed
  layer is non-zero), and reports them; like every command it first shows its level
  (ADR-010). A stroke's delta names its layer, and the memory cap merges strokes only
  within one layer.
- **Levels (D7).** Layers ride with their level: an edit of level n re-smooths the levels
  above, whose finals follow the new smoothed surface and frames while their layer offsets
  are never touched; Delete Highest Level holds the level's layers with it; Delete Lower
  Levels drops the new base's layers (their visible offsets live on in its finals; undo
  gives them back). Level 0 has no layers: it has no smoothed position or frame to hold an
  offset (a later slice may give it world-space layers).
- **Threads (ADR-011).** A layer command runs on the level worker under the mesh lock
  (`LevelController::runLayerCommand`), builds its GPU patch there and posts it straight
  to the render thread, then goes on the history on the UI thread. It is refused while a
  stroke is in flight, and strokes, level commands, undo and Import are refused while it
  runs. Which layer is current (strokes write it) is UI state per object and level in
  `app/layer_controller.h`, not part of the mesh; a stroke onto a locked, hidden or
  transparent layer is refused at the press with a status message.
- **Performance** (PRD M3, `cumadh --bench-layers`, release, RTX 3080 Laptop, 165 Hz):
  toggling one of 10 layers (each 750 k of 5.0 M vertices) at level 5, request to the
  submission of the frame showing it: p50 65-66 ms, p95 69-87 ms over 40 toggles, two
  runs (budget 100 ms). First version: p50 241 ms, p95 1036 ms. What it took: the finals,
  the BVH leaf boxes and the patch's normals computed on up to 16 threads
  (`core/math/parallel_for.h`; each index handled once and writing only its own data, so
  the bits do not depend on the threads; the patch's normals are summed per group of
  leaves over that group's neighbourhood in ascending face order, exactly as a full
  upload sums them), owner leaves found by flags, and a single queued patch no longer
  copied by the render thread. Remaining cost: about 25 ms recomputing the finals and
  boxes, 30 ms building the patch (1 M vertices with normals), a frame to upload it. A layer covering
  the whole level (`--bench-band 100`, 5 M vertices) takes p95 291-313 ms after the M3
  review's parallel listing, leaf flags and patch allocation (359 ms before): the finals
  read every visible layer's offsets (about 900 MB) and cannot be updated incrementally
  without losing the canonical order's bits (docs/STATUS.md, user decision).
- **History memory.** Each layer command keeps the vertices it recomputed (4 bytes each:
  a toggle of a 750 k-vertex layer holds 3 MB); a delete holds the layer, a merge the
  lower layer's former state. All of it is counted by `byteSize()` under ADR-010's cap.
- **Tested** (`tests/core/multires/sculpt_layers_test.cpp`,
  `tests/core/undo/layer_commands_test.cpp`, `tests/sculpt/stroke_engine_test.cpp`,
  `tests/core/bvh/vertex_patch_test.cpp`, `cumadh --smoke-layers`, `cumadh --smoke-concurrency`
  part 3): the layered final, writes at opacity 0.25, base-detail writes unchanged by an
  empty layer, the refusals, PRD M3's preservation (level 1 edited under a rippled level-5
  layer: offsets bit-identical and every final on the new surface, partial and full
  re-smoothing, and the same in the app with frames), opacity/visibility recomputing
  exactly the layer's vertices, duplicate, merge and move maths, 50 random layer
  operations and strokes undone and redone bit for bit, strokes into different layers
  never merged, a parallel patch equal to a full upload. Each was shown to fail on a
  mutant (docs/STATUS.md M3).

### ADR-014: the freeze mask: per level on the level's mesh, dense, carried up linearly

**Status: accepted and implemented (2026-10-01, M3 slice 3).** PRD M3: "Freeze (mask)
painting, invert, clear, freeze by curvature/level border; freeze affects all brushes",
must "Frozen vertices move 0.0 under any brush". MUDBOX_PARITY §3 (Freeze row: "Paints
mask; `Ctrl` erases; `Ctrl+Shift` invert") and §7 ("paintable mask; ... invert, clear,
freeze border of level, freeze by curvature (should); frozen shown as blue overlay with
adjustable opacity"). ARCHITECTURE §2.3 fixed the shape (a float per vertex per level,
weight x (1 − freeze)); every brush, and later bake, paint and the remesher's
keep-freeze-as-boundary (PRD M5), read it.

- **Storage: `Mesh::freeze`, dense, empty until used.** One `float` per vertex of a
  level, on that level's `Mesh` (`core/mesh/mesh.h`), empty while nothing on the level is
  frozen; `MultiresMesh::setFreeze` allocates it (all zero) on its first write. On the
  mesh, not beside it in `MultiresLevel`, so it goes wherever the level's mesh goes:
  copies, Delete Highest Level and its undo (the level is held whole), Delete Lower Levels
  (the new base keeps its mask), the GPU upload (`GpuMesh::upload` reads the mesh) and the
  vertex patch (`makeVertexPatch` reads it), with no new plumbing. Dense rather than
  ADR-013's sparse 64-vertex blocks: a mask is 4 bytes per vertex, a third of a layer's
  12, and it is commonly dense (Invert of a small painted area freezes everything else,
  and a sparse store would then hold every block); the whole-level operations are linear
  scans, which a flat array serves best; and a level that is never frozen costs nothing
  (an empty vector). At 41 M vertices a used mask is 164 MB beside the level's ~3 GB; the
  CPU memory estimate for a new level leaves it out (it exists only if the level below
  has one). Rejected: reusing `SparseOffsets` (Vec3 values, three times the memory, and no
  saving once inverted); a mask per BVH leaf (leaves exist only for the shown level,
  ADR-013's argument); a bit per vertex (§7's mask is graded: soft brush edges, partial
  freeze).
- **Propagation: carried up linearly when a level is added; otherwise per level.**
  `subdivide` interpolates the mask with OpenSubdiv's *varying* (linear) weights: a
  vertex's child keeps its value, an edge's child the mean of its ends, a face's child
  the mean of its corners. So the new level is frozen where the level below was, the
  mask stays in [0, 1], and the edge of a frozen region becomes a one-vertex ramp.
  Catmull-Clark weights were rejected: the vertex rule pulls a frozen vertex's child
  below 1 when its neighbours are free, which shrinks the frozen region at every level.
  Once a level exists its mask is its own: stepping (Page Up/Down) and edits of other
  levels never change it, as §2.3 has it ("per-level"). MUDBOX_PARITY does not say
  whether Mudbox carries a mask painted at level 3 down to level 1 or up to an existing
  level 4; doing so on every step would need undo records for derived masks, or would make
  undo depend on navigation (open question in docs/STATUS.md).
- **Snap.** `snapFreeze` makes values within 1e-3 of 0 or 1 exactly 0 or 1 (painting,
  smoothing, inverting, propagation). Painting accumulates (`f + (1 − f) w` per dab) and
  only a vertex right under a dab's centre ever gets `w = 1`; without the snap a painted
  vertex stopped at 0.999998 and would still have moved by two millionths of the brush.
- **Brushes (`sculpt/frozen_filter.h`).** Every weight is multiplied by `1 − freeze` at
  the gather (both copies of a symmetric dab weigh their own vertices; a Grab or Smear
  latch takes the factor with the latch). Vertices whose final weight is exactly 0 are
  also removed from the write before `StrokeRecorder::recordBefore` and `setPositions`
  (`WriteFilter`; M3 review F7 widened it from fully frozen vertices to every zero weight,
  so a vertex the stamp or stencil masks out is left out too): a zero weight asks them not
  to move, but an operator's arithmetic and `setPositions`' re-derivation of offsets
  (ADR-010) could change their last bit; removed, they are not written, recorded or
  re-smoothed, and their base detail and layer offsets keep every bit. A fully frozen
  vertex always has weight 0 (`x * 0`), so one rule covers both. (On the test meshes the
  zero weight alone already kept the bits: the filter's mutant was killed only by
  checking that frozen vertices stay out of the undo record, LESSON-TEST-024.) Topological
  symmetry moves a partner by its source's displacement times its own `1 − freeze`, and
  weighs it by its source's weight times that ratio. When no weight is 0 the filter
  passes the spans through, so every brush golden is unchanged.
- **The Freeze brush.** `BrushKind::Freeze` (the 18th, in §3's order); the stroke worker
  runs it through `sculpt::FreezeStroke`, not the `StrokeEngine` (which refuses it). Per
  dab: weight = falloff x strength x pressure; then paint `f + (1 − f) w`, Ctrl erase
  `f − f w`, Shift smooth towards the mean of the edge neighbours' values (§8 "Shift:
  Smooth while held", here the mask's; scanned like `DabRegion`'s neighbour means) and
  Ctrl+Shift invert `f + (1 − 2f) w` (§3). Default Strength 100 (Mudbox's number is not
  in MUDBOX_PARITY). Symmetry: World and Local gather around the reflected hit; Tangent
  and Topological give each gathered vertex's partner the same weight; a vertex both
  reach takes the larger weight, once. It writes no sculpt layer (a locked layer does not
  stop it). Stamps and stencils modulate it as any brush (`DabAlpha::factor`, TD-008
  resolved): the stamp faces the camera, a World/Local mirror gather takes the mirror
  image of the primary's placement, the stencil is read at each vertex's own pixel.
- **Whole-level operations (`core/mesh/freeze_mask.h`).** Invert (`1 − f`), Clear,
  Freeze by Curvature and Freeze Border. The last two add to the mask (the larger of old
  and new), so they combine with painting and with each other. *Curvature*: the umbrella
  estimate of mean curvature, `H ~ 2 |(c − p) · n| / L^2` (c the mean of the edge
  neighbours, L their mean distance, n the area-weighted normal), times R, the largest
  distance of a vertex from the centre of the bounds: dimensionless and independent of
  scale; a sphere reads about 1, a crease far more, a plane and an open mesh's flat border
  0. The dialog asks for the threshold (default 4). *Border*: §7's "freeze border of
  level" is not defined in MUDBOX_PARITY; Cumadh reads it as the shown level's open border
  (the vertices on an edge with one face), what keeps an open piece joined to what it
  meets. A closed mesh has none (the command then changes nothing and says so).
- **Undo (`core/undo/freeze_commands.h`, ADR-010 pattern).** The mask is stored exactly
  as written and nothing is derived from it, so a record is the values before and after
  of the vertices that changed: `FreezeDelta` (a Freeze stroke, recorded first-seen by
  `FreezeRecorder`; merges under the memory cap like a stroke) and `FreezeLevelCommand`
  (computes on its first `redo()`, on the level worker, and keeps only the changed
  vertices; one that changes nothing is dropped). Both show their level first, as a
  stroke does. Their `MeshChange` lists the vertices; `setFreeze` marks the BVH leaves
  owning them dirty, so the app patches the overlay through the same path as a dab.
- **Overlay.** A third vertex stream (`GpuMesh::freeze`, 4 bytes per vertex, counted in
  `levelGpuBytes`), carried in every `VertexPatch`. The matcap fragment shader mixes the
  colour towards blue by `freeze x opacity x 0.7` and darkens diagonal screen-space
  stripes (12 logical pixels apart) by `0.45 x freeze x opacity`, so frozen areas are
  never told apart by colour alone (.claude/rules/accessibility.md). The push constant
  carries the view rotation as three rows instead of a `mat4`, to make room for the
  overlay's opacity and stripe period within 128 bytes. Mesh > Freeze > Show Freeze and
  Freeze Overlay Opacity… change only the display (default 60 %).
- **Threads (ADR-011).** Freeze strokes run on the stroke worker like any stroke; the
  whole-level commands run through `LevelController::runLayerCommand` on the level
  worker under the mesh lock, refused while a stroke runs, and strokes are refused while
  they run.
- **Tested** (`tests/sculpt/freeze_test.cpp`, `tests/core/undo/freeze_commands_test.cpp`,
  `tests/core/mesh/freeze_mask_test.cpp`, `tests/core/bvh/vertex_patch_test.cpp`, the
  200-stroke worker test, `cumadh --smoke-freeze`): all 18 brushes x {no symmetry, World X,
  Topological} x {base detail, layer} on a half-frozen relief sphere: every frozen
  vertex's position, base detail and layer offset bit-identical, while the same stroke
  without the mask moves some of them; a 0.25 mask scales a dab's motion to 0.75; the
  Freeze brush's modes, mirror and undo; invert, clear, curvature and border results and
  their undo bit for bit; propagation across two level adds and its undo; patches carrying
  the mask; the overlay's stripes on screen. Mutants in docs/STATUS.md M3.

**Amended 2026-10-03 (M4 review B3).** The stripe period (12 logical pixels) is applied when
the main window is made and again on every scale change (`VulkanViewport::scaleChanged`:
`QWindow::screenChanged` and the `DevicePixelRatioChange` event), not only on a Freeze menu
change: the renderer's default of 12 framebuffer pixels was wrong at any scale but 1, so
`cumadh_smoke_freeze` failed 'show-overlay' at 150 %. `cumadh_smoke_freeze_scale2` runs the smoke at
`QT_SCALE_FACTOR=2`, since Linux xvfb runs at 1.

### ADR-015: image files through OpenImageIO in io only; images in core as a plain value

**Status: accepted and implemented (2026-10-02, M4 slice 1).** PRD M4 reads and writes
images everywhere: paint layers at 4 k / 8 k, UDIM aware; map extraction to "EXR/TIFF/
PNG" with UDIM output; IBL from EXR; paint layers that survive `.cumadh` save/load
bit-exactly (§8 stores them as EXR). M3's stamps and stencils were decoded with Qt's
`QImage`, which reads no EXR and TIFF only with a plugin Cumadh does not deploy. Where the
codec lives and what type images travel in is hard to reverse: bake and paint (engines,
no Qt, PRD D4) will be written against that type, and every format choice reaches the
`.cumadh` format.

- **One codec library, OpenImageIO, in `cumadh_io` only.** `io/image/image_io.h` reads and
  writes EXR (32-bit float or half, ZIP or PIZ), TIFF (8/16-bit, float; ZIP), PNG
  (8/16-bit) and JPEG (8-bit), choosing the writer by extension and the reader by
  content. OpenImageIO is linked `PRIVATE` by `cumadh_io`, and no `cumadh_io` header names
  it, so the engines cannot reach it through the link graph (`cumadh_assert_no_image_codecs`
  on `cumadh_core` and `cumadh_sculpt`) or by an include (`cmake/CheckHeadlessIncludes.cmake`,
  a ctest over `src/core`, `src/sculpt`, `src/bake` and `src/paint`: vcpkg's shared
  include folder would otherwise let core include `<OpenImageIO/...>` and link inside
  any executable that also links `cumadh_io`). The app decodes stamps and stencils through
  the same functions (`app/alpha_shelf.cpp`), so TIFF and EXR alphas work (§5) and
  `QImage` no longer reads image files.
- **`cumadh::Image` in core (`core/image/image.h`).** Width, height, 1-4 interleaved
  channels of one sample type (8-bit, 16-bit, 32-bit float), top row first, and a colour
  space tag (linear or sRGB). Samples live in a `std::variant` of three vectors rather
  than raw bytes, so each type is read through its own vector (no aliasing tricks).
  Half floats are not an in-memory type: a half EXR reads as floats (exact) and "half"
  is a write option. Limits: 32 768 pixels a side and 4 GiB of samples, so a corrupt
  header cannot make a reader allocate without bound. Engines get and return `Image`
  values; io turns them into files.
- **Bits.** Nothing converts on the way through: integer files read as integers, floats
  as floats; OpenImageIO's associated-alpha conversion is turned off both ways
  (`oiio:UnassociatedAlpha`), which a 16-bit RGBA PNG round trip caught (it multiplied
  colour by alpha on reading). Float EXR and TIFF, and 8/16-bit PNG and TIFF, round-trip
  bit for bit (tests).
- **Colour space** is a tag, not a conversion: PNG's sRGB chunk or gamma 1.0, EXR's
  `colorInteropID`, TIFF's EXIF sRGB flag; untagged files are linear if float, sRGB if
  integer. TIFF has no linear tag, so a linear integer TIFF reads back as sRGB
  (documented in `image_io.h`; linear data belongs in EXR or float TIFF). OpenImageIO's
  port at our vcpkg baseline requires OpenColorIO; Cumadh calls none of it.
- **UDIM** (`io/image/udim.h`): tile 1001 + u + 10 v, patterns with `<UDIM>` in the file
  name, discovery by listing the folder (four digits 1001-9999 in place of the token,
  byte for byte), ascending by tile.
- **Writes** go to `<path>.tmp` and are renamed when complete, as the OBJ writer does.
- **Rejected.** Qt's image I/O for everything: no EXR, TIFF only with a plugin, and Qt
  may not be linked below the app (PRD D4). Separate libraries per format (OpenEXR,
  libtiff, libpng) behind our own code: OpenImageIO is in the PRD's stack and RESEARCH
  §5, and wrapping three C APIs ourselves is the work it already does. An `Image` in
  `io` instead of core: bake and paint are engines and may not depend on `cumadh_io`'s
  link graph. Half as an in-memory type: it needs a half type in core for no gain until
  memory forces it (an 8 k RGBA float layer is 512 MB; revisit with paint layers).

**Amended 2026-10-02 (M4 paint slice).** The UDIM numbering (1001 + u + 10 v, the range
1001-9999, a tile's coordinates) has one home, `core/image/udim.h`; `io/image/udim.h`
keeps tile file names and discovery, bake's `UdimTile`/`tileOfUdim` and paint's
`validUdim`/`udimOfCell` are gone, and render and the app use `kFirstUdim`. A ctest
(`cmake/CheckUdimHome.cmake`) fails on the numbering written anywhere else in `src`.

**Amended 2026-10-03 (M4 review F1).** `io::decodeImage` takes the extent the caller needs
(`ImageExtent`, a paint layer's side) and refuses an image whose header says otherwise
before any pixel memory is allocated: a 69-byte PNG header claiming 16384 x 16384 asked for
1 GiB. `readImage` (user textures, of any size) has no such check; a texture too large for
memory is reported as unreadable by the thread that loads it (ADR-011 amendment).

### ADR-016: map extraction: the smoothed target, MikkTSpace, and two ways to find the source

**Status: accepted and implemented (2026-10-02, M4 bake slice).** PRD M4 extracts normal,
displacement, vector displacement, AO and cavity maps (MUDBOX_PARITY §6), and two of its
musts measure them against other applications: a vector displacement map applied in
Blender and Arnold, and a normal map against a reference bake. What surface the map is
written against, in which frame, and how a texel finds the high-resolution surface decide
whether those can pass; all three are hard to change once maps exist in users' files.

- **Module** (`src/bake`, target `cumadh_bake`, Qt- and Vulkan-free and in the isolation
  checks). A map is one `BakedTile` per UDIM tile (`baked_tile.h`): a core `Image`
  (ADR-015; 32-bit float, linear) with the tile and a per-texel coverage. `cumadh_bake`
  never links OpenImageIO: the app or a tool writes the `Image` with `io::writeImage`
  (EXR) to the tile's file named by `io/image/udim.h`. Entry point `bakeMaps(BakeInput, BakeSettings, BakeControl)` (`bake_maps.h`);
  `levelsInput` takes a target and a source level of one `MultiresMesh`.
- **The target surface** (`target_surface.h`). With "Smooth Target Model" (Mudbox's
  default, on) the target is subdivided by Cumadh's own Catmull-Clark (`subdivide()`,
  ADR-008's rules) as many steps as the source level is above it, positions without any
  sculpted detail: the surface a renderer displaces when it subdivides the low mesh
  (Blender's Subdivision Surface modifier with Keep Corners UVs and the limit surface
  off is the same OpenSubdiv refinement; Arnold's catclark comes within 0.03 % of the
  diagonal on the validation asset). "Smooth Target UVs" off refines UVs linearly inside
  each original face instead. Off, the target is baked as its own polygons, smooth shaded.
- **Frames** (`tangent_space.h`). MikkTSpace (vcpkg port `mikktspace`, zlib) on the
  target surface's fan triangles with angle-weighted vertex normals and its UVs: Blender's
  and Maya's inputs. Inside a triangle the frame is the reference's unnormalised,
  bitangent-in-the-pixel-shader convention; normal maps are encoded with its exact
  inverse. OpenGL (+Y) green by default, DirectX as an option. Rejected: ADR-008's
  edge-anchored frames (no renderer knows them), per-triangle UV derivatives (seams and
  facets in every map).
- **Correspondence** (`correspondence.h`). *Subdivision*: when the source has the
  subdivided target's faces and corners (a level of the same multires mesh, or an
  object with that topology), a point at weights w in fan triangle t of the target
  corresponds to the point at w in the same triangle of the source: exact, with no
  search distance, no misses and no artefacts where the surface folds, as Mudbox's
  "Subdivision" method and its vector displacement rule ("the same model, or two models
  that share an identical topology") describe. *Ray casting* otherwise (or on request):
  along the interpolated normal within the search distance on both sides, on a level-0
  `LevelBvh` of the source with 8-face leaves; Closest (nearest to the target), Furthest
  outside (first hit from p + d n, Blender's cage extrusion), Furthest inside; a ray that
  slips between triangles at a source vertex is retried once, tilted by 1e-4 radians. A
  miss means "no detail". Best guess: 1.5 x the largest box-face difference, at least 2 %
  of the target's diagonal. A Subdivision request that does not apply falls back to ray
  casting and says so in the result.
- **Texels** (`uv_raster.h`). Per UDIM tile (1001 + u + 10 v; the tiles the UV centroids
  fall in, or a given list), triangles binned in 8 x 8 texel cells; n x n samples per
  texel (Mudbox antialiasing 1x/2x/4x), the first triangle in order wins a sample; a
  texel a triangle touches but no sample hits gets that triangle's point nearest its
  centre (conservative coverage); a texel is the mean of its samples; then `padding`
  passes of 8-neighbour dilation. Rows run on a `WorkerPool`; AO and cavity directions
  are seeded per texel sample, so maps are bit-identical for 1, 3 or 8 threads.
- **AO and cavity** (`occlusion.h`): cosine-weighted (Malley) Hammersley directions; AO
  = 1 - occluded fraction within the max distance (default 25 % of the source diagonal);
  cavity = 0.5 + 0.5 (inner occluded - outer occluded) within a short reach (default 2 %):
  flat 0.5, concave darker, convex lighter.
- **Measured** (`tools/vdm_validate.py`, 2026-10-02, validation asset: a 54-quad UV
  sphere to level 4, 1024 x 1024; re-run on the release build after the merge with
  io/image, maps read as EXR tiles): normal map against Blender 5.1's Cycles bake
  (selected to active, same cage): 99.98 % of interior texels within 1 LSB, max 4 LSB
  at three island corners; 99.3 % of all texels including island rims.
- **Tested** (`tests/bake`): analytic planes for every map and space, tangent identities
  and mirrored/rotated UVs, the sample choices, the fallback, AO beside a wall against the
  disk-segment formula, cavity on flat ground and a sphere, supersampling, UDIM tiles,
  padding, determinism, cancellation and progress; 21 mutants, all killed (bake slice).

### ADR-017: vector displacement spaces

**Status: accepted and implemented (2026-10-02, M4 bake slice).** PRD §9 names vector
displacement correctness the top risk and a release blocker; the PRD M4 must applies a
Cumadh map in Blender (Cycles) and Maya (Arnold) with absolute-tangent settings and wants the
high-resolution surface back within 0.5 % of its bounding-box diagonal. The space
definitions are a file format: maps users export must keep meaning the same thing.

- **What is stored.** d = S - P, the source point minus the target point (ADR-016), in
  object units, 32-bit float, so renderers use midlevel 0 and scale 1.
- **Absolute Tangent (default).** Mudbox: "normal, tangent and binormal, orthogonalized
  and normalized". N = normalize(vN), T = normalize(vT - N (N . vT)), B = sign N x T from
  the MikkTSpace frame at the texel; R = d . T, G = d . N, B = d . B. Green along the
  normal is Mudbox's layout and what readers expect: Cycles' Vector Displacement node,
  space Tangent, adds `tangent * x + normal * y + bitangent * z`
  (intern/cycles/kernel/svm/displace.h, `svm_node_vector_displacement`; tangent = the
  UV map's interpolated MikkTSpace tangent, normal = the shading normal, bitangent =
  sign * normalize(normal x tangent)); Arnold's `vector_map` with `order XZY`,
  `tangent_space on`, `color_to_signed off`, tangent and normal unconnected. Cycles
  uses the interpolated tangent as is; the difference from the orthonormalised one is
  second order and bounded by the tests and by the measurements below.
- **Tangent (relative).** Mudbox keeps its relative frame private and says not to use it
  outside Mudbox ("apply the image at any scale to any random surface"). Cumadh's: d = R U
  + G s N + B V, with U, V the target triangle's dP/du, dP/dv and s = sqrt(|U x V|), so
  the stored numbers are in UV units and the same map scales with the surface: for
  stamps, stencils and Displacement Map -> Sculpt Layer, not for renderers.
- **Object**: d as is (Cycles space Object). **World**: the object's linear transform
  applied to d (`BakeSettings::objectToWorld`; meshes are in object space).
- **Validated** (`tools/vdm_validate.py`, 2026-10-02, the ADR-016 asset read by both
  renderers as a `<UDIM>` EXR tile set written through io/image; the displaced
  surface rendered from 14 orthographic views, every hit point's distance to the
  high-resolution mesh): Blender 5.1.2 Cycles max 0.016 %, RMS 0.002 % of the diagonal
  (undisplaced control 2.83 %); Arnold 7.4.3.2 (MtoA for Maya 2026, `kick`, catclark 4
  iterations, pin_corners) max 0.031 %, RMS 0.011 % (control 2.84 %); the in-house
  reference applier (`tests/bake/vdm_reference.h`, Cycles' vertex-displacement path in
  C++) max 0.010 %. The PRD tolerance is 0.5 %.
- **Rejected.** Writing the vector in the ADR-008 edge frames (no renderer can rebuild
  them); a normalised or midlevel-0.5 encoding by default (a 32-bit map needs neither, and
  every renderer's default for float maps is midlevel 0); per-triangle UV frames for
  Absolute Tangent (they jump across edges; MikkTSpace is what renderers use).
### ADR-019: paint layers as sparse 64 x 64 tiles per UDIM tile, painted per dab on the CPU

**Status: accepted and implemented (2026-10-02, M4 paint engine slice; UI, viewport
upload and the `.cumadh` container come later).** PRD M4: texture painting on the Mudbox
channels, paint layers with blend modes and opacity, projection, clone, dry brush and
airbrush on the sculpt stroke pipeline and falloff curves, UV painting at 4 k / 8 k, UDIM
aware, "8 k paint stroke latency <= 32 ms", "paint layers survive `.cumadh` save/load
bit-exactly"; MUDBOX_PARITY §7 (paint layers and their blend modes) and §9. Code:
`src/paint/` (`cumadh_paint`, Qt-, Vulkan- and codec-free, on the include scan and both link
checks), tests `tests/paint/`, benchmark `tests/bench/paint_bench.cpp`. The number is
provisional (the bake merge uses 016/017 and the PBR slice likely 018).

- **Model.** A `PaintDocument` per object holds a `ChannelStack` per channel (Diffuse,
  Specular, Gloss, Bump, Normal, Reflection, Emissive, Opacity, Incandescence: §9). A
  stack has one texture format and side for all its layers, layers bottom first (id,
  name, opacity 0-1, visible, locked, blend mode, texels) and a composite. Ids are unique
  per stack and never reused, as sculpt layer ids (ADR-013). The channel enum is paint's
  own; it maps onto the PBR slice's material channel names when the two meet.
- **Formats.** Every texel has alpha last (the paint's coverage) and 1 or 3 colour
  samples. Defaults: Diffuse, Specular, Reflection, Incandescence RGBA 8-bit sRGB; Gloss
  and Opacity value + alpha 8-bit linear; Bump value + alpha float (heights leave 0-1 and
  8 bits band when lit); Normal RGBA 16-bit linear (8 bits facet under a raking light);
  Emissive RGBA float (HDR). Any 2- or 4-channel 8/16/float format may be chosen per
  stack; sRGB only with 8 bits. All arithmetic is on linear floats: 8-bit sRGB decodes
  through a 256-entry table and encodes to the code whose rounding interval holds the
  value (a 4096-bin guess and a short walk over 255 thresholds, exactly round(encode(x)
  x 255)); every code round-trips, so untouched texels keep their bits.
- **Tiling.** A layer is a `TiledTexture`: per UDIM tile (1001 + u + 10 v, ADR-015) a
  square of `side` texels (512-8192, power of two; §9), cut into 64 x 64 tiles allocated
  on first write. 64 x 64 x RGBA8 is 16 KB, the unit of compositing, undo and (later) GPU
  upload; a dab at 8 k touches about 150 of them. An unallocated tile reads as zero, and
  equality is by content (a missing tile equals an all-zero one, by bits, so -0.0 counts).
  Rejected: dense images per layer (an 8 k RGBA8 UDIM tile is 256 MB whether painted or
  not, 1 GB as float); 32 x 32 tiles (four times the bookkeeping per dab for little
  saving at brush sizes of hundreds of texels); 128 x 128 (64 KB undo copies for a few
  texels of brush edge).
- **Blend modes and compositing.** §7's eleven modes with the W3C Compositing and
  Blending Level 1 separable formulas on linear values (Add and Subtract unclamped, so a
  float Bump layer can subtract height), composited bottom first onto a transparent
  backdrop by W3C source-over with blending (`blend_mode.h` lists every formula). The
  composite is incremental per dirty tile: paint, undo and every layer property change
  mark the tiles they can affect, and `updateComposite` recomputes exactly those from
  all layers at that key, so it equals a full recomposite bit for bit (tested over random
  edits in three formats). Blending in linear rather than in the stored sRGB codes, as
  Photoshop does by default, is a parity question for the side-by-side check.
- **Dab to texels.** A paint dab is the sculpt pipeline's dab (`StrokeSampler`: steady
  stroke, smoothing, spacing, pressure; ray cast; the radius in world units at the hit)
  with a different back half: the BVH gives the faces whose boxes meet the dab's sphere
  (`gatherFaces`, a walk of `LevelBvh`'s nodes; vertices are not enough, a large face
  holds texels under a small brush), their fan triangles go to texel space with their
  UVs and are binned to tiles by a counting sort, and each tile is rasterised alone: a
  texel whose centre is inside a triangle (edge functions, edges inclusive, the first
  triangle wins) gets its surface point by barycentric interpolation and the weight
  falloffLUT(d / r) x strength x stamp x stencil (`DabAlpha::factorAt`, §5) x the
  operator's factor, d measured in world space, so the brush is round on the surface
  whatever the UV stretch. Tiles go out over the stroke worker's `WorkerPool` (ADR-011),
  each written by one thread from its own data in a fixed order: the bits do not depend
  on the thread count (tested with 1, 2 and 7 threads and none).
- **Seams.** Texels within `padding` texels of a painted triangle but outside every
  UV triangle of the mesh are painted too, with the nearest point of the nearest such
  triangle: paint runs past each island's border, so bilinear filtering and the first
  mip levels do not pull unpainted colour across a seam. Whether a texel is inside any
  UV triangle comes from a `UvCoverage` bitmap built once per level and side (8 MB per
  8 k UDIM tile, 0.2 s for 1 M faces on 16 threads), and a covered texel is never painted
  by padding: it belongs to its own triangle, possibly of another island packed next to
  this one and far away on the surface. Rejected: a dilation pass over the finished
  texture (it cannot tell a gutter texel from an unpainted island texel, and repaints
  the whole tile per dab); a per-texel owner map (32 bits per texel, 256 MB per 8 k UDIM
  tile). Left open: a gutter texel between two islands within twice the padding takes
  the nearest gathered triangle even if a nearer one of the other island was not reached.
  *Amended (QA 2026-10):* the padding is `seamPaddingFor(side)`, side / 256 from 2 to 16
  texels (16 at 4 k and 8 k), not a fixed 2. The composite is transparent past the padding
  and the viewport samples a 4 k texture at mip levels 1 to 3, each halving the padding, so
  2 texels left a light hairline along every seam through the paint; 16 keeps a chart's
  edge painted to LOD 3.5 (tested on box-filtered mips). The cap bounds the per-dab gutter
  and binning work at 8 k.
- **Operators** (`paint/ops/`, one file each). Capped (Paint Brush, Dry Brush, Clone,
  Projection, Paint Erase): the stroke keeps a mask per texel, the strongest weight any
  of its dabs gave, and rebuilds the texel from its state when the stroke began, so a
  stroke never lays down more than its Strength however its dabs overlap (§9 opacity).
  Accumulating (Airbrush): each dab lays colour over the texel at its weight (§9 flow),
  so overlapping dabs build up. Dry Brush paints by height above the dab's area-weighted
  plane (nothing at or below it, full paint from `dryDepth` x radius up). Clone copies
  from a UV offset, from the layer as it was when the stroke began, bilinear, a whole
  texel offset bit for bit. Projection maps each texel's surface point through the
  stroke's camera to the screen and samples a colour image placed as a stencil is
  (`makeStencilFrame`, `stencilUv`), facing surface only. Paint Erase scales alpha.
- **Undo.** A stroke copies each tile before its first write; `finish` keeps the tiles
  whose content changed as `PaintStrokeDelta` (before and after, whole tiles, a missing
  tile meaning unallocated) for ADR-010's `UndoStack`. Bit-exact by construction (tested
  over 100 mixed strokes on three layers, undone and redone), counted by `byteSize()`
  under the stack's memory cap (an 8 k stroke of the benchmark holds 27 MB), and two
  strokes on one layer merge into the older's befores and the newer's afters. Tile
  copies rather than per-texel deltas: a dab rewrites hundreds of thousands of texels.
- **Persistence.** A layer becomes one `cumadh::Image` per UDIM tile it has paint in (its
  format and colour tag, unallocated tiles zero) and reads back allocating only tiles
  with non-zero bits; the metadata (channel, size, format, layers with id, name, opacity
  as the shortest round-tripping decimal, visibility, lock, blend, UDIM list, next id) is
  JSON. File names `paint/<channel>/layer<id>.<UDIM>.png` for 8/16-bit stacks and `.exr`
  for float ones, the formats ADR-015 keeps bit for bit; tests round-trip layers through
  images and through real PNG and EXR files at 8, 16 and 32 bits.
- **Performance** (release, 16 threads on the shared development machine, no GPU upload;
  `cumadh_paint_bench`: one 8 k UDIM tile on a 1 M-face plane with four UV islands framed in
  1920 x 1080, a 50-pixel brush, 200 Hz pen, spacing 0.1, five 216-dab strokes, Paint
  and Airbrush, two runs): a dab reaches about 420 k texels (the Paint Brush rewrites
  the 220 k whose mask grows); per dab p50 5.5-6.2 ms, p95 7.0-9.1 ms (Airbrush 6.4-6.8 /
  8.0-9.0); per pen sample (about two dabs and the composite of the tiles they dirtied,
  2.4-2.7 ms) p50 13.9-15.8 ms, p95 20.4-24.9 ms (Airbrush 15.8-16.7 / 24.2-24.4), max
  33-45 ms, against PRD M4's 32 ms, which must also hold the upload and a frame. A dab's
  time: finding and binning its triangles about 1.9 ms (serial apart from the triangle
  build), painting 3.7-4.7 ms on the pool (7x the one-thread time on 16 threads); the
  stroke's undo record at pen-up 16-24 ms. First version: dab p50 8.5 ms, batch p95 32-36
  ms; the per-texel codec inline (LESSON-PERF-011), a counting sort instead of sorting
  the bins, and the coverage rows looked up once per tile took it here.
- **Not yet:** paint symmetry, Ptex, the brush presets' paint fields in their JSON,
  painting through freeze. MUDBOX_PARITY's other §9 tools (Pencil, Dodge, Burn,
  Contrast, Hue, Saturation, Blur) fit the operator interface but are not in this slice.
- **Amended 2026-10-02 (M4 paint slice: painting in the app).** *Strokes:* paint mode
  (`app/paint_controller.h`) turns a press into a `PaintStrokeJob`, a `sculpt::WorkerStroke`
  on the one stroke worker (ADR-011 amended): the same sampler, falloff, stamp and stencil;
  after each batch the dirty composite tiles go to the GPU (ADR-022). *Batches:* a capped
  op whose texels depend on no dab state (Paint Brush, Paint Erase) without a stamp is
  deferred and resolved once per worker batch: the faces every dab reaches, each once with
  the dabs that reach it; one triangle build; each texel visited once with the largest of
  its dabs' weights, rebuilt once from the stroke's start. Inside the UV islands this gives
  the texels dab-by-dab painting gives, whatever the batching (tested); seam-padding texels
  take the nearest triangle of the batch's faces and may differ with batching. A batch of
  k pen samples then costs about one dab plus the strip the pen moved. *Undo record:*
  built per batch (`PaintStroke::recordAfters` copies the tiles written since the last
  batch; equal to one built at pen-up, tested), so pen-up copies only the last dabs' tiles.
  *Layer commands* (`paint/paint_layer_commands.h`): new, delete, duplicate, merge down,
  move up and down, and the properties (name, opacity, visibility, lock, blend), each a
  Command run on the level worker under the mesh lock like the sculpt layer commands
  (ADR-013), undone bit for bit (tested); the level worker flushes paint to the GPU after
  every command, undo and redo. Merge Down composites the layer onto the one below with
  its own blend and opacity. *Channels:* set up per object (Paint > Set Up Channel: 1 k-8 k,
  the formats above, the UDIM tiles of the base mesh's UVs) with one layer; the set-up is
  not an undo step. *Display:* each channel feeds the material channel of its name
  (Diffuse, Specular, Gloss, Bump, Normal, Reflection, Emissive), replacing a file texture
  there; Opacity and Incandescence have no material channel and are painted but not shown
  (`app/paint_textures.h` `materialChannelOf`). *Freeze and Mirror:* not applied to paint:
  MUDBOX_PARITY §3 lists Mirror among the sculpt tools' properties and §7 the freeze mask
  among sculpt features; neither says paint follows them (open for the side-by-side check).
  *One owner:* `PaintController::document` and `adoptDocument` hand the documents to a
  project save or export and take a loaded project's (the `.cumadh` slice).
### ADR-018: the material model, lit shading and how textures are bound

**Status: accepted and implemented (2026-10-02, M4 PBR slice).** PRD M4: "Materials:
Mudbox-style material panel; PBR lit viewport mode; lights (3 point + IBL); image-based
lighting from EXR". MUDBOX_PARITY §9 (channels Diffuse, Specular, Gloss, Bump, Normal,
Reflection, Emissive; UDIM tiles) and §10 (shading Matcap | Lit (PBR); Tone Mapping;
"Lighting: 3-point default, IBL from EXR, light presets panel"). The paint slice displays
its channels through these materials and the bake slice's maps are previewed with them, so
the channel model, the colour spaces, the tangent convention and the texture binding are
hard to reverse.

- **Material model: Mudbox's channels, shaded as spec/gloss GGX** (`core/material/material.h`).
  A `Material` keeps the §9 channels by Mudbox's names, each a constant (linear) or a
  texture path (a file, or a `<UDIM>` tile set), with an on/off and an amount (bump height
  in scene units for white, normal strength, emissive intensity) and a flip-green flag for
  DirectX normal maps. The viewport shades them with glTF's
  KHR_materials_pbrSpecularGlossiness formulas: F0 = specular, diffuse albedo = diffuse x
  (1 - max F0), roughness = 1 - gloss (GGX alpha = roughness^2), Smith height-correlated
  visibility, Schlick Fresnel, Lambert diffuse; Reflection scales the environment's
  specular light; Emissive adds colour x intensity. `toMetalRough` / `toSpecGloss` convert
  to and from metal/roughness (glTF's diffuse albedo = base x 0.96 x (1 - m), F0 =
  mix(0.04, base, m); the inverse solves the converter's quadratic for metallic), exact for
  grey materials and for pure dielectrics and metals, close otherwise. Rejected: storing
  metal/rough and naming the channels Mudbox's way (Mudbox paints specular colour and gloss;
  a painted specular map has no metal/rough equivalent per texel, and §9 lists those
  channels); a Blinn-Phong viewport (not energy conserving, and the PRD asks for PBR).
  A channel switched off shows the default material's value there, untextured.
- **Colour spaces.** Constants are linear. Textures of the colour channels (diffuse,
  specular, emissive) follow the image's tag (ADR-015: 8-bit files are usually sRGB) and
  are decoded by the GPU (R8G8B8A8_SRGB) or before upload (16-bit and float as half
  floats); the data channels (gloss, bump, normal, reflection) are read as stored. Mip
  levels average linear light. Shading is linear; exposure (2^EV), then Khronos PBR
  Neutral tone mapping (base colours below 0.8 pass almost unchanged) or a clamp, then sRGB
  encoding (in the shader for a UNORM swapchain, by the hardware for an sRGB one). The
  material panel's colour buttons show and pick sRGB and store linear.
- **Lights** (`core/material/light_rig.h`): key, fill and rim directional lights given by
  azimuth and elevation, relative to the camera by default (the model stays lit while it
  is tumbled) or to the world; an intensity of 1 on a white diffuse surface facing the light
  shows 1. One environment image, turned about +Y and scaled. The rig and the material are
  JSON files with a format name and a version (light and material presets, §1).
- **Image-based lighting, prepared on the CPU** (`render/ibl.h`). Split sum (Karis 2013):
  diffuse irradiance as nine SH coefficients convolved with the cosine lobe (irradiance /
  pi, so a constant environment gives the constant); specular as an equirect RGBA16F mip
  chain, 512 x 256 at the mirror level, one level per roughness step of 0.2, prefiltered
  by GGX importance sampling with filtered importance sampling (128 samples a texel); the
  BRDF table (64 x 64 RG16F, 512 samples a texel) once per renderer. CPU rather than GPU
  compute: the RHI has no compute pipelines yet, the results are deterministic and
  unit-tested against brute-force integration, and the cost is a background thread's
  0.1-0.3 s per environment in release (about 2 s in debug), never the UI's
  (`app/lighting_controller.h`). Equirect rather than a cube map: one 2D texture with
  explicit-LOD lookups (no seams at cube faces; the u-wrap needs no derivatives), and
  every image loader already speaks 2D.
- **Default environment.** No third-party HDRI: `tools/gen_environment.py` paints a studio
  (cyclorama, a warm key softbox, a cool fill strip, two rim strips, an overhead panel)
  and writes it as a 512 x 256 half-float EXR with its own writer (ZIPS); a ctest reads it
  through io/image. Users load any equirect EXR (or HDR TIFF, PNG, JPEG) through io/image.
- **Texture binding: one descriptor set per material, a descriptor-indexed image array, UDIM
  by table** (`render/pbr_pass.h`). Set 0 holds the lighting uniforms, the environment,
  the BRDF table, the material's uniforms, one sampler and an array of up to 32 sampled
  images: every tile of every channel of that material. The material's uniform block maps
  (channel, tile 1001..1100) to an array index or -1, so the fragment shader finds its tile
  from floor(uv), and indexes the array with `nonuniformEXT` (the tile changes from pixel to
  pixel). Unused entries hold a 1 x 1 white image, so `descriptorBindingPartiallyBound` is
  not needed; the only feature is Vulkan 1.2's `shaderSampledImageArrayNonUniformIndexing`,
  enabled when present (NVIDIA, AMD, Intel, lavapipe, MoltenVK); without it lit meshes draw
  untextured and the log says so. The array size is min(32, the device's sampled images
  per stage - 2): Vulkan guarantees 16, MoltenVK reports 128 on Apple GPUs. Tiles of one
  material may have different sizes (separate 2D images). Uniforms are written each frame
  by `vkCmdUpdateBuffer` before rendering, between barriers, so frames in flight never see
  a half-written block. Rejected: a texture array per channel (every tile the same size and
  format, and re-uploading all tiles when one changes); bindless across materials
  (`UPDATE_AFTER_BIND` and partially bound descriptors, more MoltenVK risk for no gain at a
  handful of materials). Viewport limits: tiles 1001-1100 (ten rows), 32 images per material.
- **UVs and tangents on the GPU: display vertices** (`render/display_vertices.h`). UVs are
  per face corner, the GPU's attributes per vertex, and ADR-009 keeps vertex buffers in BVH
  slot order so a dab patches one range per leaf. A mesh with UVs is drawn with its slots
  first and then one *extra* display vertex per further (vertex, UV, handedness) its corners
  have, sorted by the slot they copy: a patch of slots [a, b) also writes the extras whose
  sources lie there, one more copy range per buffer, bit for bit what a full upload gives
  (unit test of `GpuMesh::patchWrites`). Matcap and wireframe are unchanged (the wireframe
  keeps indexing slots). Rejected: per-corner attribute buffers indexed by `gl_PrimitiveID`
  (24 bytes a triangle corner: 1.4 GB at 20 M triangles) and splitting vertices without
  keeping slot order (breaks partial updates).
- **Tangents: MikkTSpace's convention, per corner, through an interface**
  (`core/mesh/tangents.h`). `TangentGenerator::cornerTangents` returns a unit tangent and a
  sign per corner; display vertices average the corners that share one. The shader decodes
  normal maps as the MikkTSpace reference recommends and Blender's baker encodes them:
  B = sign x cross(vN, vT) from the interpolated, unnormalised normal and tangent, n =
  normalize(t.x vT + t.y vB + t.z vN). Wired (M4 paint slice): `bake::MikkTangentGenerator`
  calls `bake::fanTriangles` and `computeMikkTangents` and gives each mesh corner its first
  triangle corner's tangent and sign; `main` registers it with `setTangentGenerator`. It
  lives in `cumadh_bake` rather than `src/app` so the headless tests prove it equals the
  bake's frames corner for corner. The built-in approximate generator is gone; without a
  registered generator meshes get no tangents (normal maps show unperturbed). Tangents are written by full
  uploads (each level shown); a vertex patch does not move them (they would need the faces'
  UV gradients around every moved vertex), so a level being sculpted shows its normal map
  with the frames of its last upload; a map belongs to the level it was baked on.
- **Bump** perturbs the normal by the surface gradient of the height (Mikkelsen 2010), from
  screen-space derivatives of position and three explicit-gradient height samples: no
  tangents needed, any UV layout.
- **Threads.** The renderer takes the environment maps and the materials as shared
  pointers in `FrameState` and uploads what changed before the frame that shows it (as the
  stencil image, ADR-006): it survives render-thread restarts and never makes the UI wait.
  Texture files are read on a thread pool when a material changes (an 8 k UDIM set takes
  seconds); the binding shows the channel's constant until they are in, then is made
  again (`MaterialController::loading()`); environments on the lighting controller's
  worker.
- **Overlays.** The freeze overlay (ADR-014) is applied in the lit shader on the display
  colour exactly as in the matcap shader; wireframe, grid, stencil overlay and brush cursor
  draw after either.
- **Tested.** Core: material and light-rig files (round trip, refusals), the spec/gloss
  energy rule, both conversions; tangents (plane, mirror, sphere orthogonality, sharing,
  registry). Render (CPU): half floats, SH of a constant and a linear sky, prefilter of a
  constant at every level and of a spot, the BRDF table against brute-force hemisphere
  integration (within 0.01), energy and mirror limits, texture data and mips, display
  vertices (islands, mirrored corners, patches to extras, `GpuMesh::patchWrites`). GPU:
  `cumadh --smoke-pbr` (hotkey both ways with the matcap back pixel for pixel, constant-
  environment diffuse and split-sum pixels within 3 levels, a key light, freeze and stencil
  overlays over lit shading, two UDIM tiles sampled per pixel, the golden
  `tests/golden/pbr_sphere.png`); `cumadh --bench-render --bench-shading lit
  [--bench-textured]`.
- **Measured** (release, RTX 3080 Laptop, 20 M triangles, 640 x 746 viewport with 4x MSAA,
  interleaved runs, other work on the machine): off-screen 247-257 fps matcap, 249-253 lit,
  201-204 lit with UVs (37 k seam extras) and four 2048 x 2048 textures over two UDIM tiles;
  GPU p50 3.6, 3.7 and 4.6 ms. Environment prefilter 0.17 s (512 x 256). A 20 M-triangle
  upload with UVs takes 5.5 s instead of 1.9 s (tangents and display vertices on one core).
- **Amended 2026-10-02 (M4 paint slice).** *Normals:* one definition everywhere, angle
  weighted (`core/mesh/normals.h` `computeVertexNormals`: each face's unit Newell normal
  times its corner angle, the weighting of MikkTSpace's reference bakers and Blender),
  used by the viewport, the vertex patches (`cornerAngle`, so patches stay bit-identical to
  a full upload) and the bake (`bake::angleWeightedNormals` is core's with its +Z fallback
  for a vertex without area): a baked normal map previews in the normals and tangents it
  was baked with. Sculpting is untouched (brushes use their dab region's normals and the
  levels' tangent frames); the brush goldens moved by at most 0.02 levels on average, no
  pixel over 24. *Coverage:* the lit shader shows a texture over its channel's constant
  by its alpha (t x a + constant x (1 - a); the normal map over the unperturbed normal), so
  a painted channel is transparent where unpainted; an opaque texel replaces the constant
  exactly, and the PBR golden is unchanged. *Panels:* turning Lit Shading on (by L, the
  View menu or paint mode) opens the Material and Lights panels in their place, in front,
  without taking the keyboard focus.

### ADR-020: the .cumadh project format v1: a zip of a manifest, versioned blobs and images; levels rebuilt on load

**Status: accepted and implemented (2026-10-02, M4 export slice).** PRD D11 ("Versioned
`.cumadh` project format from v1; never break backward reads"), PRD M4 must "Paint layers
survive `.cumadh` save/load bit-exactly", PRD M6 (the full project format, autosave, the
migration hook). M4 needs a project file before M6, so this is the minimal v1 that M6
extends; whatever v1 writes must be readable for as long as Cumadh exists, which makes the
layout the hardest thing in this slice to change. Code: `src/io/project/` (in `cumadh_io`),
`app/project_controller.h`; tests `tests/io/project_test.cpp`, `cumadh --smoke-project`.

- **Container: zip through minizip-ng, in `cumadh_io` only.** §8's choice of a zip. minizip-ng
  (zlib licence) is already built for OpenColorIO, which OpenImageIO requires, so it costs
  no new port; libzip (BSD-3) and miniz (MIT) were the alternatives in RESEARCH §5. Only
  `io/project/zip_archive.cpp` includes it (its low-level `mz_zip` API, no writer helpers:
  no hash or NTFS-time extra fields), and nothing outside `cumadh_io` links it: a link-graph
  check on the engines and a ctest that scans `src/` and `tests/` for its headers. JSON
  entries are deflated; binary entries and images are stored (§8: "store, not deflate,
  for large blobs"; PNG and EXR are compressed already). Zip64 is chosen per entry from
  its size. Reading looks entries up by name only (never extracts to disk, so a hostile
  name goes nowhere), checks each entry's recorded size and its CRC-32, and caps what one
  entry may allocate (JSON 64 MiB, blobs 8 GiB). JSON is Cumadh's own `core/json`
  (shortest round-trip numbers, so floats come back bit for bit); nlohmann/json was not
  needed.
- **Layout v1** (`io/project/project.h`, `project_layout.h`):
  ```
  manifest.json                      {"format": "cumadh-project", "version": 1, "objects": [...],
                                      "lights": "lights.json", "camera": {...},
                                      "bookmarks": [{"slot": 3, "camera": {...}}]}
  lights.json                        the light rig (core/material/light_rig.h, its own version)
  objects/<n>/base.bin               level 0's mesh (MESH)
  objects/<n>/freeze<k>.f32          level k's freeze mask, where it has one (MASK)
  objects/<n>/level<k>/detail.f32    level k's base detail (OFFS)
  objects/<n>/level<k>/layer<id>.f32 sculpt layer `id` of level k (OFFS)
  objects/<n>/material.json          the object's material (core/material/material.h, versioned)
  objects/<n>/paint/<channel>.json   a paint channel's stack (paint_persistence.h, versioned)
  objects/<n>/paint/<channel>/layer<id>.<udim>.png|exr   its layers' images
  ```
  An object's manifest entry: name, visible, activeLevel, base, freeze (level 0), and per
  level above the base: level, vertices, detail, freeze, nextLayerId, layers (id, name,
  opacity, visible, locked, file) and finalHash; then material and paint where present.
  Every entry is named by the manifest, so a reader never guesses names. `<n>` is the
  object's position. Camera: focus, pivot, distance, yaw, pitch, field of view, clipping,
  projection.
- **Blobs** (`project_blobs.h`): a 16-byte header (magic "CMDB", or "CREB" before ADR-033; a kind, the kind's own version,
  zero) and little-endian numbers, floats as their bits. MESH: counts, a flag word (bit 0
  UVs), positions, faces (first corner, corner count), corners, UVs per corner. OFFS: the
  vertex count and ADR-013's 64-vertex blocks, each stored when any of its values has a
  bit set (an all-+0.0 block is left out; -0.0 and subnormals are kept), block indices
  strictly ascending. MASK: a count and floats in [0, 1]. Each kind is versioned on its
  own, so a later format can add a kind or a version of one and keep reading v1's.
- **Levels are rebuilt, not stored.** A level is one Catmull-Clark step of the level below
  (ADR-008) plus its detail and layers (ADR-013): loading builds each level from the one
  below exactly as adding it did, puts back the detail, the layers and the level's own
  freeze mask (dropping the one building carried up, ADR-014), and recomputes the finals
  with `levelFinal`, the expression every rebuild uses (ADR-010). The finals then come back
  bit for bit (tested on every array of every level, -0.0 and subnormal offsets included).
  Storing the levels instead would add 36 bytes a vertex (smoothed, frames, finals: about
  1.5 GB at 41 M vertices) for nothing a rebuild does not give; the price is the rebuild's
  time on load (seconds for the densest levels, ADR-008), which runs on a worker with
  progress. The manifest keeps a hash of each current level's finals; a load that rebuilds
  other bits (a future subdivision change, a different compiler's arithmetic) still opens
  and says so in its warnings. A level that was stale when saved (waiting to be re-smoothed
  after an edit below) is saved as its offsets and loads current: what showing it gives.
  So v1 files mean ADR-008's subdivision rules forever: a later change to them keeps v1's
  rules for v1 files.
- **Paint** (ADR-019): each layer as one image per UDIM tile it has paint in, PNG for 8- and
  16-bit stacks and float EXR for float ones (the formats ADR-015 keeps bit for bit), encoded
  in memory through OpenImageIO's IO proxies (`io::encodeImage`, `io::decodeImage`, added to
  `io/image`), plus the channel's metadata JSON; composites are rebuilt on load. Tested at
  8 bits sRGB (two layers, blend and opacity, two UDIM tiles), 16 bits (tile 1011) and float
  (-0.0 and a subnormal kept), every tile compared by bits.
- **Versions and refusals.** The manifest's `version` is the file's; v1 readers refuse a
  newer one with "written by a newer version of Cumadh (project format N; this version reads
  formats up to 1). Update Cumadh to open it." A later reader adds its upgrade steps where
  `loadProject` notes it, oldest first, and keeps reading v1 (D11). Refused with a message
  naming the file and the entry: not a zip, truncated (anywhere), a checksum mismatch, no
  manifest, malformed JSON, another program's zip, a missing or mis-sized entry, a level
  whose rebuilt vertex count differs, duplicate layer ids, an active level the object
  lacks, a paint image of the wrong size, a newer blob version, NaN positions, masks out
  of [0, 1]. Nothing reaches the scene until the whole file has been read.
- **Writes** go to `<path>.tmp`, renamed over the file once the archive is closed; a failed
  or cancelled save leaves the old file as it was and removes the temporary one.
- **In the app** (`app/project_controller.h`): File > New Project (Ctrl+N), Open Project
  (Ctrl+O), Open Recent (ten, numbered mnemonics, Clear), Save Project (Ctrl+S), Save
  Project As (the platform's Save As key), every one a remappable hotkey command. Modified =
  the edit history away from its clean marker, or a material, the light rig or an object's
  visibility unlike what was saved or opened; the title carries Qt's `[*]`; New, Open, a
  recent file and closing the window ask Save / Don't Save / Cancel (scripted runs never
  ask). New, Open and Save are refused while a stroke (sculpt or paint), level or paint
  layer command, undo or redo is in flight (the M2 B2 rule); opening and saving run on a
  worker behind a window-modal, cancellable progress dialog, and the save holds the
  viewport's mesh lock while it reads the meshes and the paint.
- **Paint source** (amended 2026-10-02, the m4 merge of this slice with the paint slice):
  the scene's paint has one owner, `PaintController` (ADR-019 amended). Save and Export
  read its live documents (`PaintController::sceneDocuments()`: one per scene object, null
  where none, with a shared owner that keeps them alive until the worker is done) under the
  mesh lock, after the B2 refusal has ruled out a stroke or command; Open replaces the scene
  (which drops the old paint: `PaintController` follows `sceneChanged`) and hands each
  object's loaded document to `PaintController::adoptDocument`, which gives its channels
  their GPU textures and sends the composites (ADR-022). If a document cannot be adopted
  the open is reported as failed and the file is not made the current project, so Save
  cannot overwrite it without its paint. New and Import clear paint the same way. The
  temporary holder this slice had (`ProjectController::paint(i)`, `setPaintSource`) is
  gone: no copy of a document exists outside `PaintController`. Tested in the real app by
  `cumadh --smoke-paint` steps 8-14 (smoke_paint.h) and 15 mutants (docs/STATUS.md).
- **Not in v1:** brush presets and the stamp/stencil libraries (§8's `presets/`, M6),
  object transforms (Cumadh has none yet), textures embedded in the file (a material's paths
  are saved as they are), autosave and crash recovery (M6). Bookmarks a file does not hold
  are left as they were when it opens.
- **Bounded reading** (amended 2026-10-03, M4 review B1, F1, F2). Nothing is allocated from a
  size the archive alone claims, and the open as a whole has a memory budget
  (`ProjectControl::budget`; the app passes the levels' budget, `LevelController::budget()`).
  Before any level is built, each object's levels are estimated from the base's counts and
  Catmull-Clark's exact refinement (`refinedCounts`, `levelCpuBytes`, `buildTransientBytes`, the
  shown level's BVH and GPU bytes): a file that needs more is refused with how much it needs
  and the limit ("it needs about N GB of memory to open (level k of "name"), more than this machine
  allows (M GB: Cumadh's memory budget ...)"); a listed vertex count that disagrees and a level past 32-bit
  indices are refused there too. (A 2 kB file listing thirteen levels of one quad reached 12 GB
  before.) Blobs are read at the size their own head and the manifest call for
  (`ZipReader::readPrefix`, `readExact`): an archive that records another size is refused before
  anything is allocated (a 1 MB file held a 1 GiB `base.bin` of zeros). A paint image's entry is
  capped from its channel (the raw texels plus an eighth and 1 MB) and decoded only at the
  channel's side (ADR-015 amendment). The entries read, the base meshes, the levels and the
  paint layers are one running account. Opening at a lower level was not offered: a file's
  higher levels hold detail a lower one cannot show, so the file is refused instead.

### ADR-021: FBX export through Cumadh's own binary FBX 7.4 writer

**Status: accepted and implemented (2026-10-02, M4 export slice).** PRD M4 "Export OBJ/FBX
with maps"; MUDBOX_PARITY §12 "Export: ... FBX (with materials + map references)". ufbx
(ADR-007) only reads. Code: `src/io/export/` (`fbx_export.h`, `obj_export.h`,
`export_scene.h`), `app/export_controller.h`; tests `tests/io/export_test.cpp`, the
`cumadh_fbx_export_imports_in_blender` ctest.

- **Own writer, not Assimp.** A hand-off FBX needs meshes with polygons and UVs, a material
  and texture references; that is about 500 lines (`fbx_export.cpp`) against Assimp (BSD-3,
  RESEARCH §5) with its whole importer and exporter set, its own scene model to convert to,
  and FBX export that has varied between releases. The format is documented by the
  community from files, and the writer was checked against a file Blender 5.1 itself
  writes (node by node, by a small dump script) for the nodes readers need.
- **Binary, version 7400.** Blender reads no ASCII FBX, so ASCII would fail the PRD's own
  check. Written: the header extension, the fixed file id and creation time readers expect
  together, `GlobalSettings` (Y up, front +Z, right-handed, unit scale 1), `Definitions`,
  per mesh a `Geometry` (positions as doubles, `PolygonVertexIndex` with the last corner of
  each polygon as -(index + 1), UVs `ByPolygonVertex`/`IndexToDirect`, one material for all
  faces), a `Model` under the root, a Phong `Material` (diffuse and specular colours, a
  shininess exponent from gloss), per map a `Texture` and `Video` (absolute file name and
  relative name) connected to the material property Maya and Blender read (DiffuseColor,
  SpecularColor, ShininessExponent, Bump, NormalMap, ReflectionFactor, EmissiveColor,
  TransparentColor, DisplacementColor), the connections, an empty take and the standard
  footer. Arrays uncompressed (every reader takes encoding 0). No normals (readers compute
  them), no animation, no blend shapes. Deterministic output. FBX 7.4's 32-bit offsets
  limit a file to 4 GiB; a larger export is refused with that reason (7.5's 64-bit offsets
  are the way past it if needed).
- **Checked.** ufbx reads the file back (`tests/io/export_test.cpp`): the mesh's positions,
  UVs and corners bit for bit through `io::loadFbxFile`, the material's name and colour, and
  each texture's relative and absolute file name. Blender 5.1.2 imports it (ctest
  `cumadh_fbx_export_imports_in_blender`, label `blender`, skipped where Blender is absent):
  one object of the right name, 49 vertices and 36 polygons at level 1 of a 3 x 3 grid,
  every position and per-corner UV within 1e-6, the material, and the diffuse texture on
  the Principled BSDF's Base Color, the normal map on Normal through a Normal Map node, the
  specular map on Specular IOR Level. Maya was not available to check.
- **OBJ** (`obj_export.h`) writes the same scene: `o` groups, a `vt` per corner, `usemtl`,
  and an MTL (`Kd`, `Ks`, `Ns` = 1000 x gloss^2, `map_Kd`, `map_Ks`, `map_Ns`, `norm` plus
  `map_Bump` for the normal map, `bump` only without one, `disp`, `refl`, `map_Ke`,
  `map_d`); floats in their shortest round-tripping form, so positions and UVs come back
  bit for bit (tested).
- **What export writes** (`export_scene.h`): the visible models at each one's shown level or
  a chosen level (refused, saying which, if that level waits to be re-smoothed); each
  material's textures copied beside the file (every tile of a `<UDIM>` set) and referenced
  relative to it; each paint channel's composite per UDIM tile (PNG for 8/16-bit, EXR for
  float, bit for bit), referenced in place of the material's texture for that slot, and
  with paint layers "per layer" each layer's images too (MUDBOX_PARITY §9 "export flattened
  or per layer"); sculpt layers flattened (the level as shown), or "per layer" one more mesh
  file per layer holding the level's base detail plus that layer alone at its opacity, what
  Maya and Blender take as blend shape targets. A multi-tile map is referenced by its
  `<UDIM>` pattern (Maya and Arnold read it; some OBJ readers do not; the export says so).
  Per-layer displacement maps (each layer baked alone) are not in this slice.

### ADR-022: paint textures change in place on the GPU, 64 x 64 blocks with exact mips

**Status: accepted and implemented (2026-10-02, M4 paint slice).** PRD M4 "8 k paint stroke
latency <= 32 ms": an 8 k RGBA8 UDIM tile with its mips is 341 MB; re-uploading it per dab
is out of the question, and the display must show exactly what the composite holds (the
`.cumadh` and export write the composite, so the viewport must not differ from it).

- **One image per painted UDIM tile, identity by object** (`render/live_texture.h`): a
  `LiveTexture` is a shape (side, texel format) shared by the paint side and the material
  binding (`MaterialTextureTile::live`). The render thread's `LiveTextureStore` makes its
  image the first time a material uses it, all zero (transparent: nothing painted, which
  is what an empty composite is), cleared with `vkCmdClearColorImage`, every mip level.
- **Patches, not uploads.** After a change the writer (the stroke worker per batch, the
  level worker after a command, undo or redo) recomposites the dirty 64 x 64 tiles and
  converts each into its block's levels 0-6 (`render::blockLevels`: 64 x 64 down to 1 x 1)
  and, through `render::BlockPyramid`, one texel of each level above, recomputed from the
  blocks' 1 x 1 values. Both use the floats, the 2 x 2 order and the encodings
  `textureFromImage` uses for the whole image, so with power-of-two sizes the image equals
  a full upload of the composite byte for byte (tested over five paint formats; the paint
  smoke reads the GPU back). A `TexturePatch` (the texture, its regions) goes to the render
  thread, which records the copies into the next frame through the slot's own staging
  buffer after the vertex patches (LESSON-PERF-006): one layout transition per image, a
  region written twice in the frame only once with its newest bytes, nothing waits.
- **Order.** A channel's paint changes on one thread at a time (ADR-011's one writer), so
  its patches reach the render thread in the order of the changes and are applied in that
  order. A patch whose texture has no image yet waits (with every later patch of that
  texture) until a material uses it; one whose texture is gone is dropped. A render thread
  that starts again (a new surface) has empty images: the viewport's `rendererStarted`
  makes the paint controller queue a job on the stroke worker that sends every painted
  block again.
- **Format.** The material channel decides: an 8-bit sRGB colour channel stays
  `R8G8B8A8_SRGB` (the GPU decodes), 8-bit data `UNORM`, 16-bit and float `RGBA16F`
  (`texelFormatFor`). Alpha is the paint's coverage; the shader shows the texture over the
  constant by it (ADR-018 amended). Mip levels encode sRGB through a table of the formula's
  255 thresholds (no pow per texel; equal to the formula for every float, tested).
- **Rejected.** Re-uploading a whole UDIM tile per batch (341 MB); generating mips on the
  GPU with `vkCmdBlitImage` (filtering is the driver's, not averaged in linear light for
  sRGB, and not bit-exact with what `.cumadh` and export write); a dense CPU mirror of each
  texture to copy regions from (another 341 MB per tile; the composite's sparse tiles and a
  128 x 128 pyramid of block values are enough); reading the composite on the render thread
  (it would need the mesh lock in the frame loop, which a level job may hold while it waits
  for the render thread).
- **Measured:** docs/STATUS.md M4 paint slice (`cumadh --bench-paint`, `cumadh_paint_bench --batch`).

### ADR-023: GPU texture painting, CPU tiles authoritative between strokes

**Status: accepted and implemented (2026-10-02, M4 GPU paint slice); the pass rule passed (results at the end).** PRD M4
must "8 k paint stroke latency <= 32 ms" fails on the CPU path (TD-011): at the brief's load a
dab reaches about 330-420 k texels at about 8 ms of CPU work, and a 200 Hz pen brings about two
dabs every 5 ms. User decision (2026-10-02): "GPU painting + recommend NVIDIA". PRD D9 put GPU
brush work after CPU evaluation ("CPU first; GPU compute later"); the CPU path (ADR-019) stays
the deterministic reference and the fallback. PRD D3 holds: Vulkan 1.3 core through the RHI,
compute shaders only, on any 1.3 device (MoltenVK on Apple M2, lavapipe in the Linux tests).

- **(a) Where the paint lives.** The CPU `PaintDocument` (ADR-019) stays the authority
  between strokes: undo records, `.cumadh` save (ADR-020), export (ADR-021) and bake read it as
  before. The GPU holds, per painted channel, a *tile pool*: one storage buffer of 64 x 64
  tiles in exactly the CPU tile's bytes (the stack's format: 8-bit sRGB or linear, 16-bit,
  float; 2 or 4 channels), used as a cache. The stroke worker (one writer, ADR-011) decides
  which (layer, tile) lives in which slot and uploads a CPU tile the first time a job needs it;
  tiles nobody is writing may be evicted and uploaded again later. During a stroke the GPU is
  ahead for the painted layer: its tiles change only on the GPU, and the CPU layer keeps the
  stroke's start. At pen-up the worker asks for a readback of every layer tile the stroke
  touched and every composite tile it recomposited, waits for it (bounded, 10 s), copies the
  bytes into the CPU document unchanged and builds the `PaintStrokeDelta` from the CPU's
  befores and those afters: undo and redo are bit-exact against what the GPU held, by
  construction. (As built: tiles the brush has left are read back while the stroke goes on,
  without waiting; pen-up waits only for the last dabs' tiles, bounded at 10 s, not 2 s:
  lavapipe takes seconds at 8 k.) In GPU mode *every* composite tile and every display write comes from the GPU
  (strokes, the flush after undo, redo and layer commands, and adopting a loaded document),
  and composites are read back the same way, so the display, the CPU composite and an export
  are the same bytes, and a composite after Save -> Open or after undo is bit-identical to the
  one before (the GPU is deterministic). A render thread that starts again re-displays the CPU
  composite as it is. If a job cannot finish (the render thread stopped or restarted, a
  readback times out, the tile budget is exceeded), the stroke is replayed on the CPU from its
  recorded samples (the CPU layer still holds its start), with a status message; the replayed
  composite is the CPU's and is displayed through the GPU engine.
- **(b) The algorithm: compute over texel tiles, a port of `dab_texels.h`.** The worker keeps
  the CPU front half unchanged (`StrokeSampler`, BVH ray cast, `gatherFaces`,
  `DabTriangles::build` and its tile bins, the falloff LUT, `DabAlpha`'s stamp and stencil
  frames, each op's per-dab state: the Dry Brush plane, Clone's source tiles, Projection's
  image frame and camera). A job carries the triangles (texel-space corners, area, UDIM, world
  corners, normal), the bins, the dabs, the tiles' coverage rows and per tile its pool slots
  (layer, stroke start, stroke mask). The paint shader runs one workgroup per tile: every
  texel finds its triangle as `forEachTexel` does (the first triangle of the bin whose edge
  functions all have the area's sign or are 0, computed with `precise` so the inside decision
  and the edge values round as on the CPU; then, for an uncovered texel, the nearest triangle
  within the padding, the earlier on a tie), its surface point, its weight (falloff LUT lerp x
  strength x stamp x stencil x the op's factor) and the op: capped ops (Paint, Dry, Clone,
  Projection, Erase) through a float stroke mask per texel and the stroke-start copy of the
  tile, the Airbrush accumulating; then `paintOver` and the format's encoding (sRGB by the same
  255 thresholds as `texture_format.h`, integer rounding as `unitToUInt8/16`, decoding through
  the CPU's own tables, uploaded once). Batches follow ADR-019: Paint Brush and Paint Erase
  without a stamp resolve all the dabs of a worker batch in one pass (largest weight), every
  other stroke one pass per dab, in order. The composite shader composites every visible layer
  bottom first at each dirty key (`compositeLayer`, the eleven W3C modes), and the display
  shader writes the composite block's levels 0-6 and, from a per-UDIM buffer of block values,
  one texel of each level above, encoded as `textureFromImage` does (the same 2 x 2 order,
  `precise`, sRGB by the display thresholds, halves rounded to nearest even in integer code),
  then copies them into the `LiveTexture`'s image (ADR-022). Rejected: rasterising the UV
  triangles with the graphics pipeline (its top-left fill rule and its own barycentrics do not
  reproduce the CPU's edge-inclusive first-triangle rule, so island borders and the seam
  padding would differ from the reference by whole texels, and a render target per region
  adds layout traffic); dense per-layer images (an 8 k RGBA8 UDIM tile is 256 MB per layer,
  1 GB as float); mips by blits (ADR-022: not linear-light, not bit-exact).
- **(c) Equivalence with the CPU reference** (pre-registered). Fixed strokes with every brush
  (Paint, Airbrush, Dry, Clone, Projection, Erase; a stamp and a stencil) and every blend
  mode, in 8-bit sRGB, 8-bit linear, 16-bit and float stacks, painted once by the CPU path and
  once by the GPU, compared texel by texel over every touched layer tile and composite tile.
  Pass: for integer formats every sample within 1 LSB, for float |d| <= 2^-18 x max(1, |v|);
  except that texels whose owning triangle differs (a texel centre on an edge to within float
  rounding, or at the padding's limit) may differ more, and there must be at most 0.05 % of the
  painted texels of those. GPU results must be bit-identical when the same strokes are painted
  twice on the same device (determinism), and the display image must equal the CPU's
  `blockLevels` of the read-back composite byte for byte.
- **(d) Threads.** The stroke worker builds a job per batch and posts it to the render thread
  (`RenderThread::postPaintJob`, like the patches of ADR-011/022); the render thread records it
  into a command buffer of its own and submits it at once on the one queue, before the next
  frame, whose first commands are ordered after it by a barrier; it never reads the CPU
  document and never waits for a worker (ADR-006). The UI thread never waits. The worker waits
  only at pen-up, and the level worker after a flush, for a readback (bounded; the render
  thread signals it after the submission's fence). A job for a render thread that has gone, or
  that does not know the channel's pool (it restarted), is refused and its readback reported
  failed at once, so nothing waits out its timeout for a lost job.
- **(e) Pass rule** (pre-registered, before any measurement). On the RTX 3080 Laptop here,
  release, machine idle, `cumadh --bench-paint 1000000` (1 M faces, one 8192 x 8192 Diffuse
  tile, Paint Brush 50 px, 200 Hz pen moving 10 px a sample, 10 strokes of 120 samples) at
  spacing 0.1 and at spacing 0.25, each run on the CPU path and on the GPU path interleaved
  (CPU, GPU, CPU, GPU per spacing): the GPU path **passes** if every GPU run's pen-sample to
  frame-submitted latency has p95 <= 32 ms at both spacings, with undo bit-exact and no
  validation error. Reported beside it: p50, p95, max, and GPU milliseconds per dab
  (timestamps around the paint submissions). If a GPU run misses, the numbers are recorded for
  a user decision; the measure is not changed.
- **Memory budget.** A pool grows by doubling, up to the smallest of the device's
  `maxStorageBufferRange`, 2 GiB and half its largest device-local heap; all pools together
  stay under that half heap (the RTX 3080 Laptop: 2048 MB a pool, 4008 MB in all). Tiles of other layers and of finished strokes are evicted first
  (least recently used); the tiles a stroke is writing are not. A stroke whose own tiles do
  not fit is painted on the CPU instead, with a message naming the budget. An 8 k RGBA8 UDIM
  tile fully painted is 256 MB per layer (16 KB a tile), float RGBA 1 GB.
  **Amended 2026-10-03 (M4 review B2): one budget authority.** The cache had been sized from
  the per-pool limit while the engine enforced the smaller total over pools, masks and
  pyramids, so on a GPU with up to 4 GB (half the heap = one pool's limit) every job past the
  total was refused, reported as a lost readback, and every stroke was painted twice. Now
  `paint::GpuMemoryBudget` (`paint/gpu_budget.h`) is the one account: the engine makes it from
  the device (`PaintEngineInfo::ledger`), each channel's tile cache reserves every growth of its
  tile and mask pools in it before handing out a slot (a refused growth changes nothing), and
  the engine reserves each display pyramid's growth in it. Tile pools stop at three quarters of
  the total (a stroke holds per painted tile a live tile, a start copy and a composite tile and
  one mask, so its masks are at most a third of its tiles); masks stop a thirty-second short
  of the total, which only pyramids use (87 KB per 8 k UDIM tile). A cache gives its pools back
  when it goes or resets; a stroke that falls back resets its cache into new pools (a new
  `GpuChannel`, so the engine drops the old ones). A job the engine refuses for the budget
  fails its readback as `Failure::Budget` and the fallback says so; after any refusal the
  channel's later works are refused until a fresh one, so nothing builds on paint the GPU never
  did. Measured with `cumadh --paint-gpu-budget` (release, 8 k, 1 M faces, 10 strokes): at 2048 MB
  with the pool limit equal to the budget (a 4 GB card's shape), 512 MB and 512:256 MB, 0
  fallbacks and 0 refused jobs, undo bit-exact (the review's probe at 64 MB: 290 refused jobs);
  at 64 MB, where an 8 k stroke's 125 MB cannot fit, each stroke falls back once with the
  budget message and no job is refused. `cumadh_paint_pool_equals_budget` checks the pool-equals-
  budget shape on every run. A channel's cache is shared, and a paint stroke holds the one it
  paints with (F3); a fallback marks every tile the GPU stroke touched dirty so the replay
  shows them all again (F4).
- **macOS** (amended 2026-10-03, M4 review F8). Metal's fast math may reassociate and contract
  floating-point operations, which the refined division and root rely on not happening:
  `platform::prepareVulkanEnvironment` sets `MVK_CONFIG_FAST_MATH_ENABLED=0` before the Vulkan
  instance is made (MoltenVK reads its configuration when the loader loads it), overriding the
  user's environment. Not yet run on a Mac.
- **As built** (code: `paint/gpu_work.h`, `gpu_tile_cache.h`, `gpu_paint_pass.h`,
  `gpu_paint_stroke.h`; `render/paint_engine.h`; `shaders/paint_*.comp`, `paint_common.glsl`;
  `app/paint_textures_gpu.cpp`, `paint_stroke_job.h`, `viewport/render_thread_paint.cpp`;
  `gpu::createComputePipeline`). The engine needs 8 storage buffers per stage, workgroups of
  256 and 16 KB of shared memory (every desktop driver, lavapipe and MoltenVK have them), else
  painting stays on the CPU with "Painting runs on the CPU: <why>". Divisions and square roots
  in the shaders are refined to the CPU's correctly rounded results (Markstein; the remainder
  exact by Dekker's product, the correction by `fma()`; LESSON-PERF-014). A tile the stroke
  touched but never painted keeps its composite from before the stroke (LESSON-ARCH-009).
  Tiles stay in the pools between strokes until the CPU changes them (undo, redo, layer
  commands and loading invalidate the cache). Opacity and Incandescence, which no material
  shows, paint on the CPU.
- **Equivalence (c), measured.** `cumadh --smoke-gpu-paint`, 64 cases (every brush, a stamp and
  a stencil, in 8-bit sRGB, 8-bit two-channel, 16-bit, float and float two-channel; every blend
  mode in 8-bit sRGB and float; Paint and Airbrush on 64 islands shuffled in UV 1 texel apart;
  two fallbacks): on the RTX 3080 Laptop every layer and composite sample equals the CPU's bit
  for bit (largest difference 0), two GPU runs are identical, undo and redo restore the GPU's
  readback bit for bit (composites included), and the display texture equals `blockLevels` of
  the composite byte for byte. On lavapipe (Linux, Mesa) it passes the pre-registered
  tolerance. Before the division refinement the NVIDIA run failed the rule in float stamp,
  stencil and projection cases (0.05-0.08 % of painted texels beyond 2^-18), and 16-bit
  composites differed by up to 3 LSB in 0.04 % of texels: the measure was not changed, the
  arithmetic was.
- **Pass rule (e), measured** (release, RTX 3080 Laptop at 165 Hz, viewport 1707 x 883, machine
  idle, runs CPU, GPU, CPU, GPU per spacing; `docs/STATUS.md`): pen sample to frame
  submitted, p95 **20.8 and 21.6 ms** at spacing 0.1, **21.8 and 18.2 ms** at 0.25 (p50
  9.7-11.0 ms, max 33-91 ms); the CPU path 2162 / 2800 ms and 305 / 420 ms. GPU time 1.08 ms
  per dab at spacing 0.1 (jobs p50 1.7 ms, p95 3.7 ms), the worker's CPU 3.6-5.2 ms per batch;
  undo bit-exact and no validation error in every run. **Passed.**

### ADR-024: remesh and reprojection

**Status: accepted and implemented (2026-10-03, M5 slice 1).** PRD M5: "QuadriFlow
integration: target polycount, adaptive density, preserve sharp edges, symmetry,
keep-freeze-as-boundary" and "Project multires detail from old mesh onto new remeshed base",
with the musts "Remesh of a 2 M-tri scan to 20 k quads completes < 30 s; output >= 98 % quads;
no non-manifold edges" and "Reprojected detail after remesh differs from source by < 0.2 %
bbox diagonal". Cumadh extension: Mudbox has no remesher, so no MUDBOX_PARITY section applies.
What a remesh does to an object's levels, layers, mask and paint, and how it is undone, are
hard to change once users rely on them; the vendored solver's changes are hard to carry
forward. Code: `src/remesh` (`cumadh_remesh`, Qt- and Vulkan-free, in the link-graph and include
checks), `third_party/quadriflow`, `app/remesh_controller.h`, `app/remesh_dialog.h`; tests
`tests/remesh` (16 cases, `[remesh]`), `cumadh_remesh_bench`, `cumadh --smoke-remesh`.

- **QuadriFlow, vendored** (`third_party/quadriflow`, `README.cumadh.md`, every change in
  `patches/cumadh.patch`). Upstream's licence is BSD-3-Clause with the LBNL "Enhancements"
  paragraph (RESEARCH §5 had said Apache-2; Blender's README says MIT). Only the remesher's
  files; LEMON 1.3.1's headers (BSL-1.0) header-only; Eigen from vcpkg with `EIGEN_MPL2_ONLY`.
  Changes: no Boost (Boykov-Kolmogorov from Blender's MIT adaptation of Boost.Graph's header:
  LEMON's push-relabel `Preflow` was tried and gave a quarter of the quads asked for, since a
  maximum flow is not unique and QuadriFlow relies on Boykov-Kolmogorov's short paths); every
  `exit()` a `std::runtime_error`; the SAT pass that ran an external `minisat` through
  `system()` removed; `rand()` replaced by pcg32 (same field on every platform, no global
  state); split vertices remember their parents (so per-vertex data follows Initialize's edge
  splits); a per-vertex target scale for adaptive density; `SimplicialLLT` under
  `EIGEN_MPL2_ONLY` (MPL-2 since Eigen 3.4; SparseLU took a second a solve); the integer flow
  solved first in the region within 16 arcs of an unbalanced equation, then on the whole graph
  from the residuals that left (a maximum flow of the whole graph either way); OpenMP where the
  compiler has it (results do not depend on the thread count: the field solves run in
  graph-colouring phases), `EIGEN_DONT_PARALLELIZE` (Eigen's own OpenMP made each solve of the
  final pass ten times slower). QuadriFlow is built optimised in Debug too.
- **Pipeline** (`remesh.h` `remeshSurface`): (1) the source is a copy of one level of the object
  (`takeSource`, under the mesh lock): its final positions, so the visible sculpt layers are in
  it at their opacity, and its freeze mask; (2) triangulated; (3) options applied (below); (4)
  QuadriFlow behind `quad_remesh.h`, its output cleaned (`mesh_cleanup.h`: repeated corners,
  duplicates, faces around a non-manifold edge, unused vertices); (5) reprojection. Open borders
  are always kept (QuadriFlow's boundary constraints). Same input, options and seed, same mesh.
- **Options.** *Target quads*: QuadriFlow's face count (the result lands within about 10 %).
  *Preserve sharp edges*: QuadriFlow's dihedral test (60 degrees). *Symmetry* (ADR-012's World
  plane through the origin or Local plane through the base's centre): the source is cut at the
  plane (`symmetry_cut.h`, crossings made once per edge and put on the plane exactly), the half
  remeshed with its cut as a kept border, mirrored with reversed winding and welded where border
  vertices lie within a quarter quad of the plane; the topology is then exactly mirrored, which
  remeshing the whole surface would not give. *Keep the frozen region as a boundary*: a
  per-vertex mask's border is a staircase one edge deep, so the mask is smoothed over about a
  quad's width and the triangles cut along its 0.5 contour (`frozen_border.h`); the contour's
  edges are QuadriFlow feature edges and line constraints (a point and a direction taken across
  half a quad of the contour) of the position and orientation fields. Measured: the border's
  distance from the nearest new edge falls from 0.18 to 0.06 quad sides on average and from 0.55
  to 0.16 at worst (`[remesh]` test, scan at 24 k triangles to 1 200 quads); an edge loop
  follows it, not exactly on a curved border (QuadriFlow's integer solve places the loop's
  vertices; straight borders come out within 0.001 quad sides). *Adaptive density*: QuadriFlow's
  own adaptive mode follows only the field's bending and changed nothing measurable, and its
  index map ignored the scale; Cumadh gives its scale solve a target from the relative curvature
  (`core/mesh/freeze_mask.h`) smoothed over a quad's width (density 1 + curvature / mean, at most
  5, normalised so the face count stays near the target) and runs the index map with the scale:
  on a box, quads along the edges are 0.57 of the faces' in area (1.0 without).
- **The constraint hook for guide curves** (PRD M5, a later slice). `FieldConstraints`
  (`quad_remesh.h`): per input vertex a direction and a point with weights, set on the finest
  level of QuadriFlow's hierarchy and propagated before the orientation field is solved, plus
  feature edges; vertices Initialize adds inside a feature edge take their parents' constraints.
  The frozen border uses it now; guide curves (Instant Meshes' orientation constraints) fill it
  (ADR-026: `FieldConstraints::guides`).
- **Reprojection** (`reproject.h`). Levels are built on the new base one at a time (ADR-008);
  each vertex looks for the source along its frame's normal with the bake's ray casting
  correspondence (ADR-016, Closest, best-guess search distance), the nearest surface point where
  the ray finds nothing (`closest_point.h`, counted), and the offset goes into the level's base
  detail through world space as ADR-008 requires, finals by `levelFinal` (ADR-010). Each level
  holds what the one below could not; editing a lower level later carries the detail along (D7).
  Automatic level count: until the top level has the source's quad-equivalent faces, at most 6,
  and none past the levels' memory budget less what the old mesh and the history hold (a
  smaller count is reported).
- **Layers, freeze, masks, paint (the decisions).** (1) *Sculpt layers are flattened*: the new
  levels reproduce the source level's surface, visible layers at their opacity included; the
  new mesh has no layers; hidden layers and the detail of levels above the source level are not
  carried over. Per-layer reprojection is deferred (TECHNICAL_DEBT TD-014). (2) *The freeze mask*
  (Cumadh's mask, ADR-014) is carried: sampled at the new base from the source's nearest points,
  then up the levels as every new level inherits it. (3) *Paint and UVs*: the new mesh has no
  UVs, so the object's paint is taken off with the old mesh and kept by the command; the UV
  slice's unwrap gives the new mesh UVs to paint on. (4) The dialog's note says all this, and
  when paint, layers or higher levels would be lost a question names them first (scripted runs
  do not ask). Undo gives everything back.
- **Undo** (ADR-010, ARCHITECTURE §2.5 "full snapshots"). `RemeshCommand` holds the multires mesh
  not shown and swaps it with the object's (moves: every level, offset, layer, mask, BVH and
  staleness mark comes back bit for bit); `byteSize` counts it, so ADR-010's cap sees it (a
  remesh bigger than the cap stays as the newest entry and older ones are trimmed). The paint
  rides in the command's `attachment`; `LevelController`'s history-step hook swaps it on undo and
  redo (`PaintController::swapPaint`, under the mesh lock).
- **Threads** (ARCHITECTURE §7, ADR-011). The remesh runs on a `BackgroundJob` (window-modal
  progress with Cancel, checked between QuadriFlow's steps and between and inside the levels),
  holding the mesh lock only while it copies the source; the result is applied by
  `LevelController::runMeshCommand` on the level worker under the lock, and the shown level
  uploaded whole. Refused while a stroke, a level command, undo or redo, or another job runs,
  and on a source level waiting to be re-smoothed.
- **Measured** (`cumadh_remesh_bench`, release, Ryzen 7 5800H laptop, 8 cores / 16 threads, 32 GB;
  the generated 1 997 568-triangle scan to 20 000 quads): 18 828 quads, 0 triangles, 0
  non-manifold edges, 0 boundary edges; reprojected to 3 levels (1.2 M faces), the deviation
  from the scan both ways max 0.0054 %, mean 0.0003 % of the diagonal (must < 0.2 %: met); the
  quad remesh 31.1-32.3 s and 2.3 s more for the reprojection (must < 30 s: **not met on this
  machine**; docs/STATUS.md M5 slice 1 says what would meet it). Before Cumadh's changes the same
  run took 106 s on one thread.
- **Rejected.** Blender's `extern/quadriflow` patch as a whole (its other changes come from a
  GPL project's tree; only the MIT-labelled max-flow header is taken). Push-relabel, Dinic and a
  widening cascade of regions for the integer flow (slower or worse quads, measured). Remeshing
  the frozen and the free part separately and stitching them (the borders' vertex counts would
  not match; triangles along the seam). Coarsening the source before QuadriFlow was left to the
  decimation slice (amendment below).

**Amendment, 2026-10-03 (M5 slice 3a): pre-coarsening.** Before QuadriFlow, a source of more
than 4 x `coarseTrianglesPerQuad` (10) triangles per target quad is decimated to 10 per quad
(`remesh/decimate.h`: Garland-Heckbert quadrics, half-edge collapses, open borders and, with
"keep the frozen region as a boundary", the frozen border kept as chains; the symmetry cut is a
border, so it stays on the plane). Only QuadriFlow and the frozen-border and density steps see
the coarser surface: reprojection still samples `RemeshSource::surface`, the full source, so
no detail is lost. Why 10: QuadriFlow's Initialize splits every edge longer than half a target
quad's side, so it never solves on fewer than about that many triangles per quad; measured on
the 2 M-triangle scan to 20 k quads, the mesh it solved on was 2.03 M faces without
pre-coarsening, 675 k at 20 per quad, 576 k at 10 (200 k split up), and its integer max flow
12 / 8.4 / 5.2 s; coarser gains nothing and the decimation takes longer. The 4x threshold: below
it the decimation's own time is not won back (and small remeshes, the tests' among them, behave
as before). Result: quad remesh 24.0-27.6 s in three loaded runs (of which decimation 2.9-3.6 s),
detail against the full source max 0.0049 % (must < 0.2 %), 100 % quads, 0 non-manifold edges.
`RemeshOptions::coarseTrianglesPerQuad = 0` turns it off (`cumadh_remesh_bench --coarse`).
Rejected: one priority queue of collapses (16 s for 2 M -> 400 k: a vertex collapsed onto
repeatedly gathers a large fan, and every collapse recosts it); passes that also froze the
moved vertex's neighbours (twice the passes, 4 s); vertex clustering (no error bound, does not
keep borders or the frozen border).

*Amended 2026-12-03 (remesh rework R2, docs/design/remesh-rework.md): the threshold.* Any
piece of more than `coarseTrianglesPerQuad` triangles per target quad is decimated, not only
one of more than 4 x that. QuadriFlow's base is better on the decimated copy than on a source
of uniform subdivided triangles (the decimation's follow the curvature): the Head starter's
422 k triangles to 20 k quads, the cage's largest distance from the source 1.74 to 1.23 % of
the diagonal and the top level's source-to-new distance 1.49 to 0.82 %; the Skull's 2.33 to
1.83 % (the source-to-new figures with rework R3's cage fit too). The level count was ruled out (the dense Head at 2 levels stays at 0.08 %, the Head at
3 levels is worse), and so was the triangulation's diagonal (no consistent effect). Not every
starter gains: on the decimated Rabbit QuadriFlow leaves one knot at a paw the untangling does
not open. The decimation now also runs in the `[remesh]` tests' larger remeshes.

**Amendment, 2026-12-03 (remesh rework R2): per piece.** A source of several pieces (the
connected parts, faces sharing a vertex: the Skull starter's cranium, jaw and 28 teeth) is
remeshed one piece at a time (`mesh_pieces.h`, `remesh_piece.h`): each piece gets its area's
share of the target, at least `kMinimumPieceQuads` (200; the rest shared by area among the
larger pieces), and goes through pre-coarsening, the frozen border, QuadriFlow, clean-up and
untangling on its own; the new pieces are joined, then mirrored and welded. A piece QuadriFlow
fails on (an error, no faces, under 0.6 of its target, or with symmetry its cut closed so the
halves cannot weld: the Skull's jaw, which gave 31 pieces from 30) is tried again up to twice
(amended in rework R6: each time asked for its target divided by the last attempt's yield, or
twice the last ask when it gave nothing usable, between 1 and 4 times the target;
`retryTarget`; never again for a count that gave nothing usable), the usable attempt with the
most faces but at most 1.25 times the target kept, or when only larger ones are usable the
smallest of them (with symmetry the Skull's jaw closes its cut at its 764 quads and is usable
only at 1 528 asked, 1 782 made) (before R6 the retries asked twice and four times the target and measured shortness against
the doubled ask, so the Skull's guided cranium, whose first solve had failed, came out at 23 069
quads for 12 873 asked and took 200 s; the failure itself was QuadriFlow's slope estimate running
out of memory in a stuck walk after 170 s, now bounded, `third_party/quadriflow/README.cumadh.md`);
a piece still unusable, or
of under `kMinimumRemeshTriangles`, is kept as its triangles (`RemeshReport::keptPieces`)
rather than failing the whole remesh (a single-piece source reports QuadriFlow's error as
before). Reprojection then searches
each new piece only on its own source piece (the one most of its base vertices are nearest
to), so touching or nested pieces do not borrow each other's surface. Why: solved as one mesh,
QuadriFlow shared one target and one field among all pieces, so a tooth got a handful of quads
or none, and a level vertex near a piece's contact took the neighbour's surface. `[remesh]`
tests: pieces found and joined; the targets' shares; two touching spheres; a tiny piece beside
a big one; with symmetry, two cut pieces weld into as many pieces.

**Amendment, 2026-12-03 (remesh rework R2): fold-safe reprojection.** Replaces the ray along
the frame's normal, nearest hit on either side (ADR-016's Closest), which inside an ear rim, a
lip corner or a thin wall took the far side as often as the near one, so neighbours landed on
opposite sides (spikes and shards). Now (`reproject.h`): the base's vertices take the nearest
source point on a triangle facing their way; each level vertex then looks only in the sphere
about its parents' found points (their mean; radius their spread plus `kRegionSlack` (1) of
its mean edge lengths) and only at triangles facing its frame's normal (`SurfaceRegion`,
`closest_point.h` `regionHit` / `regionClosest`): the line's hit nearest its smoothed
position, else the region's nearest point (counted, `regionFallbacks`), else, as a counted last
resort, the whole surface's nearest point (`nearestFallbacks`). After each level a spike guard
replaces an offset longer than `kSpikeLength` (3) edge lengths, or `kSpikeDeviation` (2) edge
lengths from its neighbours' mean, by the unflagged neighbours' mean (clamped, counted
`reprojectSpikes`), except within `kCreaseReach` (2) edge lengths of a source crease sharper
than 150 degrees, where a sharp offset is the surface's own. Cost: reprojection about 4 times
slower (0.3 to 1.2 s for the Head starter, 20 k quads to 2 levels, release; the 2 M bench is
measured by rework R6). Measured with `cumadh_remesh_quality` (rework R1), with the threshold
change above: offset spikes 0 on every case (the Head 25, the Skull 155 before), the Skull's
folded edges 2 176 to 1 483; the remaining folds on the Head sit at the ear, the outer eye
corners and the mouth corners, where the base is coarser than the part (rework R4). The quality
tool measures a level coarser than the target against its Catmull-Clark-smoothed copy, the
surface the remesh reprojects from, and counts folds beyond the source's own.

**Amendment, 2026-12-03 (remesh rework R3): cage fit.** QuadriFlow puts the new base's
vertices on the source, so its faces are chords and its Catmull-Clark limit surface lies inside
the source on rounded shapes: the base level lost volume and every level above carried the
difference as offsets. After clean-up and untangling, and before the halves are mirrored and
welded, each piece's base is fitted (`cage_fit.h`): `kCageFitRounds` (4) rounds, each taking
the base's limit positions (one Catmull-Clark step, then the limit stencil: (n^2 v + 4 sum e +
sum d) / (n (n + 5)) inside, (a + 4 v + b) / 6 along an open border, a corner stays), each
limit position's nearest source point on a triangle facing its normal's way, and moving the
vertex by `kCageFitDamping` (0.8) of the difference, at most half its mean edge length. A move
is undone for a face's vertices when it would turn the face over, give it a reflex corner it
did not have (Catmull-Clark folds such a quad: on the Bear starter, 8 folded edges at level 1
without this test), or fold an edge that was not folded. Held: open-border vertices, and with
"keep the frozen region as a boundary" the vertices within 0.1 quad sides of its feature edges,
with "preserve sharp edges" the vertices of base edges whose faces turn more than 60 degrees
(the limit surface rounds them: fitted, a box's corners moved half a quad off);
with symmetry, a border vertex within a quarter quad of the plane moves along the plane only,
so the halves still weld. The fit runs against the piece's full surface, not the decimated
copy. `RemeshReport::cageFitVertices`, `cageFitUndone`, `cageFitSeconds`. `[remesh]` tests: the
stencil on a regular grid is the B-spline's; a sphere's cage fitted so its smooth surface's
largest distance and volume error fall to a tenth; open borders held, the cut kept on its
plane. Measured (`cumadh_remesh_quality`, against R2): the cage's volume error on the Head
-0.110 to -0.017 %, the Skull -0.727 to -0.234 %, the Female Body -0.880 to -0.072 %, the Hand
-0.429 to 0.013 % (its cage's largest distance 0.263 to 0.051 %, its 10 folded edges gone);
the Skull's top-level source-to-new distance 2.20 to 1.83 %. The cage's largest distance on
the Head (1.23 %) does not move: it is the source's ear rim, which the coarse base does not
reach (rework R4). Its time (`cageFitSeconds`) is left to rework R6's 2 M bench.

**Amendment, 2026-12-03 (remesh rework R4): density from curvature and thinness, on by
default.** Adaptive density is on by default (`RemeshOptions::adaptiveDensity`, the Remesh
dialog's box checked; owner's decision on the rework spec). The wanted density
(`remesh_density.h`) is the larger of the curvature density above (1 + curvature / mean, at most
5) and a thinness density, (2 side / thickness)^2: the thickness is the smaller of two medians
over seven rays (the normal and six at 30 degrees), one into the surface (the distance through:
an ear's rim, a nasal wall, a finger) and one out of it (the gap to a facing surface: the mouth's
slit, an eyelid's corner, the cleft between toes), looked for out to two quad sides. A thin spot
is a line a vertex or two wide, so its density is first spread to the vertices within a quad
side (the larger kept), then the whole is smoothed over a quad's width and capped at 8 times the
area-weighted mean (quads at most 8 times smaller in area than the average); QuadriFlow's scale
target normalises it per piece as before, so the target count and the per-piece minimum still
set the totals. On the decimated triangles it costs 0.3-0.8 s a remesh (`densitySeconds`).
Measured (`cumadh_remesh_quality --all`, against R3): the Head's top level 0.447 / 0.821 to
0.295 / 0.441 % of the diagonal both ways and its cage 1.231 to 0.755 %, the Foot's folded
edges 48 to 5 and crease spikes 28 to 3, the Rabbit's 126 to 75; but QuadriFlow folds more with a
varying scale: the Head's folded edges 261 to 382, the Skull's 1 460 to 2 330, the Female Body's
564 to 1 041. The tool's former "-adaptive" cases are now "-uniform" (adaptive density off).
R4 also solved a piece of 1 000 quads or more that still folded after the untangling again with
the next seeds (at most 3 attempts), keeping the fewest folds the untangling left; removed in R6
(it tripled the Head's QuadriFlow time, 20 to 60 s), which took the Head back to 0.337 / 0.936 %
and 720 folded edges. **Restored 2026-12-03 (owner's decision: shape first, the Head is the hand
test) with a new choice.** Same trigger (`remesh_piece.cpp`: a piece asked for 1 000 quads or
more whose untangling left folds, retried while the attempt kept still has them; never on a
short piece's finer retries, so the two retries do not stack; `RemeshReport::seedRetries`, the
quality CSV's `seed_retries`; `untangleFoldsLeft` is still counted). Each attempt is now cleaned,
untangled and cage-fitted, then measured: the fitted base's folded edges, and the largest
distance both ways between its limit surface (the base's faces at their limit positions) and the
piece, through the piece's BVH, built once after the first QuadriFlow run. `preferAttempt`: when
one attempt lies more than 1.3 times farther than the other, the nearer wins unless it also has
more than 1.3 times the folds (then neither is clearly better and the earlier stays); otherwise
the fewer folds win, then the smaller distance; ties keep the earlier, so seed 0 wins them. The
folds counted are the fitted base's, not the untangling's: on the Rabbit those were 2, 2 and 1
for seeds 0 to 2 (R4 kept seed 2, whose top level has 75 folded edges against seed 0's 1); the
fitted base's are 1, 4 and 6. The ratio is 1.3, under the 1.42 at which the Female Body's seed 2
would count as comparable and win on folds (at 1.5 it did: 1 500 folded edges for 2 104, but
0.824 % out for 0.446); the Head takes seed 2, its R4 pick, and the Rabbit keeps seed 0 at any
ratio from 1.2 to 1.5. Measured (`--all`, against R6): the Head back to 0.295 / 0.441 % and 382 folded edges, its
symmetry and guide cases better too (0.271 / 0.423, 0.147 / 0.367 %), the Rabbit and Female Body
unchanged (seed 0 kept), the Skull's back distance 2.133 to 1.895 %, the symmetric Skull's 3.798
to 1.200 %. Mixed: the uniform and guided Skull trade a larger back distance (1.832 to 2.265,
1.725 to 2.059 %) for fewer folds (2 492 to 2 179, 2 104 to 1 770), the guided Head's alignment
8.87 to 10.56 degrees. The cost is the retried pieces' QuadriFlow time again (Head about 20 to
60 s). The 2 M bench does not retry.

### ADR-025: Auto UV: base UVs, xatlas with a light fork, two passes, painted controls

**Status: accepted and implemented (2026-10-03, M5 slice 2).** PRD M5 asks for "xatlas
integration: auto unwrap, protect/attract painting, seam painting, symmetry unwrap, packing
with margin, UDIM distribution, UV editor view (view-only in MVP)", with the must "Auto UV of
test head: zero overlapping charts, stretch metric within xatlas defaults, symmetric halves
mirrored when symmetry is on" (MUDBOX_PARITY §13: xatlas auto-UV supersedes Mudbox's Quick
UV mapping dialog). Where UVs live, how they are saved and how they meet paint are hard to
reverse. Code: `src/uv` (`cumadh_uv`, Qt- and Vulkan-free), `third_party/xatlas`,
`app/uv_controller.h`, `app/uv_layout_dock.h`; tests `tests/uv/`,
`tests/io/project_uv_test.cpp`, `cumadh --smoke-uv`.

- **Where UVs live.** As before: one UV per corner of the base mesh (`Mesh::uvs`), and every
  level's UVs are what subdivision gives from the base's (ADR-008's face-varying rules,
  `FVAR_LINEAR_CORNERS_ONLY`). Auto UV unwraps the base and `MultiresMesh::setBaseUvs`
  recomputes each level's UVs from the level below (`subdivideUvs`, the code `subdivide`
  itself now uses), all levels computed before any is written, and bumps `uvGeneration()`,
  which caches of UV-derived data compare (paint's UV coverage, `PaintObject::coverageFor`).
  Rejected: unwrapping the shown level (levels are rebuilt from the base on load, ADR-020,
  and their UVs would no longer follow); storing level UVs (a function of the base's).
- **xatlas, vendored, with a light fork** (`third_party/xatlas/FORK.md`; no vcpkg port at our
  baseline, MIT). Two needs stock xatlas has no input for: (1) polygons kept whole: xatlas
  grows charts triangle by triangle, so a quad could be split between charts, which one UV
  per corner cannot express; the fork makes a polygon's triangles one *planar region*, the
  unit xatlas already grows charts by. (2) Per-edge costs: added to growing a chart across an
  edge, length-weighted like xatlas's seam metrics; a cost at `kForcedSeamCost` is a forced
  seam (never crossed, never merged across). xatlas's piecewise fallback for a chart it cannot
  flatten can still split a polygon (7 of the test head's 2 610 faces): such a polygon becomes
  a chart of its own, flat in its plane at the same density (`repairedFaces`). Built
  optimised in every configuration (`src/uv/xatlas/CMakeLists.txt`): unoptimised it took 16 s
  per unwrap in debug tests.
- **Two passes** (`uv/unwrap.h`). Pass 1: xatlas's default `ChartOptions` (charts, LSCM) on
  the faces fan-triangulated as the viewport draws them. Every chart is turned so its UV
  triangles wind as the surface does (no mirrored textures). Pass 2: xatlas's packer in its
  UV-mesh mode (`uv/uv_pack.h`): charts moved, rotated to their axis (a true rotation; its
  "rotate charts" transposes, a mirror, and is off) and scaled by one common density, the
  densest at which they fit `tiles` UDIM tiles of `resolution` texels (bracket and bisect,
  within 3 %, about six packings). Margin: xatlas pads each chart by half the margin, rounded
  up, which left at least the margin (2, 5, 8 texels gave 4.0, 8.1, 10.2 on the test head at
  1 k). Tile numbers come from `core/image/udim.h` only.
- **Symmetry** (`uv/uv_symmetry.h`). ADR-012's topological mirror, seeded on the chosen axis
  (so posed models work): faces are flooded into groups without crossing the centre line; of
  a group and its image, the one more on the positive side is unwrapped, the other copies its
  mirror faces' UVs reflected. The unwrapped half is packed at double width into a tile
  `margin` texels narrower, upright (no rotation), then halved into the tile's left half; the
  copy is reflected about the tile's centre line (u -> 1 - u), so the halves' layouts are exact
  mirror images and never overlap, with the margin kept across the centre line.
- **Protect, attract, seams** are three masks over the base's vertices on the scene object
  (`SceneObject::uvControls`, `core/scene/uv_controls.h`), painted with the Freeze brush (its
  stroke, falloff, overlay and level mapping: base vertex v is vertex v of every level) and
  stored from Mesh > UV > Protect / Attract / Seams > Set from Freeze; Show as Freeze loads one
  back into the base level's freeze to see and repaint it; Clear removes it. Each is an undo
  command. Edge cost = 3 x strength x mean(attract - protect) of its two ends (3 is above
  xatlas's maxCost 2, so attracted edges stop chart growth). A painted seam stroke is a band
  a few edges wide: each connected painted group becomes the shortest edge path between its
  two farthest vertices, forced into the cut (a closed loop is painted as two strokes). With
  symmetry the controls of both halves apply to the unwrapped half. A mask sized for another
  base (after Delete Lower Levels) is ignored, not cleared, so undo makes it apply again.
  Measured on the test head (crown region): seam length 7.4 unpainted, 3.2 protected, 11.5
  attracted; a painted seam's 30 edges all cut.
- **Saved in `.cumadh` format version 2** (amends ADR-020): an object's optional `uvControls`
  lists its painted masks as MASK blobs (`objects/<n>/uv_<mask>.f32`); the UVs themselves
  already travel in the base's MESH blob. Version 1 files read as before, with no controls
  (`A version 1 project still opens, with no UV controls`); a v1 reader refuses v2 files as
  newer, as ADR-020 promised.
- **Undo and jobs.** The unwrap runs as a cancellable `BackgroundJob` with progress on a copy
  of the base and controls (taken under the mesh lock), so the window stays responsive and
  nothing it reads can change. Its result is applied as one `AutoUvCommand` through
  `LevelController::runLayerCommand` (on the level worker, under the lock); the command keeps
  the base's UVs before and after, recomputes the levels' (the same bits: subdivision is a
  function of base UVs and topology), and reports `MeshChange::topology`, on which
  `runLayerCommand` (and undo/redo) upload the shown level whole: its display vertices split
  at the new seams (ADR-018).
- **Paint** is kept, not transferred: Auto UV on an object with paint layers first asks, saying
  the paint will no longer line up and that Edit > Undo puts the old UVs back so it lines up
  again. Transferring paint to the new UVs (rebaking through the correspondence of ADR-016) is
  backlogged (TECHNICAL_DEBT). A painted channel keeps the UDIM tiles it was set up with.
- **UV Layout panel** (view only): the base's UV edges drawn with plain Qt painting over the
  dashed, numbered tiles they use, cached as an image; a keyboard-readable line above says
  what it shows (object, charts, tiles, the last Auto UV's time), and the picture carries it as
  its accessible description.
- **Measured** (debug build, xatlas optimised, RTX 3080 Laptop machine): the test head (2 610
  faces) unwraps in 3.9 s at 2 k (pass 1 0.13 s, the packing search the rest; a single-tile
  1 k unwrap of the smoke's 600-face head 0.6 s). PRD must: 0 overlapping UV triangle pairs
  (3 788 triangles); stretch L2 1.0067 against xatlas defaults' 1.0078, Linf 2.21 against 7.48;
  with symmetry 0 overlaps, every face's mirror within 1e-6 of the reflection, L2 1.0083
  (1.0078) and, posed, 1.048 (xatlas defaults 1.004: within the 5 % the test allows).
- **Amendment, 2026-10-10 (Linux check): the stretch the test compares.** "Within xatlas
  defaults" was L2 and Linf each within 5 % of stock xatlas. Linf is one sliver triangle, and the
  slivers differ between standard libraries (libstdc++: ours 6.04, stock 1.84; MSVC: 2.21 and
  7.48), so the test now compares L2 and the area-weighted 99th percentile of the triangles'
  largest stretch (`Stretch::p99`: all but the worst 1 % of the surface; MSVC 1.133 against
  1.143), each within 5 % of stock, and bounds Linf at 10 only to rule out a broken chart.
- **Amended 2026-12-02 (ADR-034).** Few seams is now the default pass 1; this ADR's xatlas
  charts are the **Charts** method, which the PRD must above still tests. The packer refuses a
  packing in which xatlas shrank a chart (ADR-034), which changes the layout of charts larger
  than a tile. A fourth mask, Density, joins protect, attract and seams.
- **Rejected.** Per-face weights only (a seam runs along edges; a painted band of faces became
  sliver charts); forcing every edge of a painted seam band (slivers again); repairing a split
  polygon by extending its chart (it overlapped neighbours); packing both halves independently
  (twin charts would not stay mirror images); paint transfer in this slice.

### ADR-026: guide curves for the remesher

**Status: accepted and implemented (2026-10-03, M5 guides slice).** PRD M5: "Guide curves painted
on surface → orientation-field constraints (Instant Meshes method); curve density influence",
with the must "Guide curves visibly steer edge flow on the test head (loops around eyes/mouth) —
visual golden test with reviewer sign-off". Cumadh extension: Mudbox has no remesher and no guide
curves, so no MUDBOX_PARITY section applies. Where curves live, what they are anchored to and
how they enter the `.cumadh` format are hard to change once files hold them. Code:
`core/multires/guide_curves.h`, `core/undo/guide_commands.h`, `remesh/guide_field.h`,
`remesh/quad_remesh.cpp` (`constrainToGuides`), `app/guide_controller.h`,
`app/guide_stroke_job.h`, `io/project` (`GUID` blob); tests `[guides]` (11 cases),
`cumadh --smoke-guides`, `tests/golden/guides_off.png` and `guides_on.png`.

- **Storage: per object, anchored on the base.** `SceneObject::guides`: curves of
  `SurfaceAnchor {base face, corner, s, t}`: the level-1 child quad of the face's corner and a
  point in it, in the quad's role frame. Catmull-Clark's child numbering (a face's children are
  consecutive, child j holds the parent's corner j; LESSON-API-004) maps the anchor to any level
  by walking down (and a hit on any level to an anchor by walking up), so one anchor names the
  same spot on every level and moves with sculpting; on its own level a point comes back where it
  was drawn, on others within a tenth of a base face (flat-mesh test). A topology hash of the base
  (`topologyHash`, positions excluded) says which base the anchors belong to: after a remesh or
  "Delete Lower Levels" the curves are hidden and unused, and undo brings them back with the old
  base (TD-018: carrying them across). Rejected: world positions (they drift off a sculpted
  surface and do not say which level they were on); anchors in `MultiresMesh` (the remesh command
  would carry them, but every level operation's undo would have to as well).
- **Drawing** (`app/guide_stroke_job.h`): Mesh > Guide Curves > Draw Guide Curves is a mode like
  paint mode; a press records input on the UI thread and runs a `sculpt::WorkerStroke` on the
  stroke worker (ADR-011): each sample, and points every 4 pixels between samples, cast into the
  shown level and anchored; Ctrl erases the curves within the brush's Size of the stroke. Mirror
  (ADR-012): World and Local reflect the points, Tangent and Topological carry them through the
  topological map, and each lands on the nearest surface point. The change is made on the worker
  and returned as a `GuideCurvesCommand` (before and after sets: curves are kilobytes) for the
  history (ADR-010); Clear is the same command run as a layer command. The overlay is the
  objects' curves on their shown levels, lifted 0.2 % of the level's size off the surface, drawn
  with the wireframe pipeline in orange (TD-020: one pixel wide), plus the curve being drawn.
- **Constraint model** (`quad_remesh.cpp`). The remesh controller evaluates the curves on the
  source level (under the mesh lock, with the source) into `RemeshOptions::guideCurves`; with
  symmetry, curves are mirrored onto the half that is remeshed. On QuadriFlow's finest level:
  every vertex within half a quad of a curve gets a hard (weight 1) direction constraint along the
  tangent before the constraints are carried up (QuadriFlow averages them into the coarse levels,
  so the coarse fields turn with the curves, as Instant Meshes' strokes do); after, the vertices
  out to two quads get `guideWeight` (smoothstep) soft constraints on the finest level only
  (carried up they would turn hard). Measured and rejected: the same weights set on every level
  (coarse vertices far from a loop took its tangent: worse quads), position (line) constraints on
  the band (no better), a band of 0.75 quad (15.1 against 12.6 degrees), a reach of four quads
  (19.8), QuadriFlow's adaptive scale for guides alone (a little better at 6 000 quads, twice the
  time).
- **Density.** "Density along curves" (1 to 4 times, Remesh dialog) multiplies the wanted density
  by up to that factor with the same weight and turns adaptive density on (ADR-024's target
  scale): at 3 times, edges near the curves 0.067 against 0.086 (2 000 quads, 1 678 faces
  against 1 415).
- **`.cumadh`.** An optional per-object manifest key `guideCurves` {file, curves, points} naming
  `objects/<n>/guides.bin`, a `GUID` v1 blob (project_blobs.h). Read under ADR-020's bounded
  rules: its size from the manifest's counts (`readExact`), checked against the open's memory
  account before it is read, every point checked against the base; a set whose hash names another
  base is left out with a warning (none is written). Files without the key read as before; the
  key needs no version bump of its own: the file stays at format version 2 (ADR-025), whose
  optional `uvControls` is added the same way.
- **Acceptance (PRD M5 guide must).** The test head (`makeTestHead`: eye and mouth sockets, a
  nose; generated, as no head in the tests had sockets) remeshed to 10 000 quads without and with
  loops round the eyes and mouth: mean folded angle between the new edges within half a quad of
  the curves and the curves 22.0 degrees without (a uniform spread gives 22.5), 12.6 with (69 %
  within 15 degrees against 35 %; headless, 80-cell head); in the app with the curves drawn
  through the pen path 22.0 and 16.7. The figure moves by several degrees with small changes of
  the input (QuadriFlow's integer solve), so the tests check a margin (with below 0.85 of without)
  and the golden pair is the reviewer's evidence. Steering needs room: a loop about seven quads
  across or more; at 2 000 quads the field turns but the quads cannot (TD-019). Time: 24.0 s
  with guides against 23.7 s without (headless debug build, QuadriFlow optimised).
- **Amendment, 2026-10-10 (Linux check): goldens per standard library.** QuadriFlow shuffles
  with `std::shuffle`, whose sequence each standard library defines for itself, so libstdc++ (and
  libc++) give other quads from the same input and seed, and `cumadh_smoke_guides`' remeshed frames
  differ from the signed-off pair. Making the shuffle portable would change the Windows output
  and the signed-off goldens, so it stays. The two remeshed frames (`guides_off`, `guides_on`) are
  compared with their goldens in MSVC builds only (`_MSVC_STL_VERSION`); elsewhere those steps are
  judged by the alignment check alone (guided below 0.85 of unguided), which every build runs.
  The headless thresholds were re-derived the same way (`remesh_options_test.cpp`).
- **Amendment, 2026-12-03 (remesh rework R5): guides steer without scattering singularities.**
  Measured in R1 (F4): constraints hard on a half-quad band and carried up the whole hierarchy
  turned the coarse fields far from the curves, where one coarse vertex stands for a wide area
  and many curve directions: on the Head starter the singularities rose 96 to 150, about 60 % of
  the increase more than two quads from any curve. Now (`quad_remesh.cpp` `constrainToGuides`,
  `guide_field.h`): the curves are resampled to a quarter of a quad and smoothed
  (`smoothGuideCurves`, eight Laplacian passes, open ends kept, closed loops smoothed all round);
  nothing is carried up: after the other constraints are propagated, only the levels whose
  vertices are at most three target quad sides apart get guide constraints, weight 1 within half
  a quad of a curve easing (smoothstep) to 0 at two quads; where two curves cross more than 20
  degrees from along or across each other, the shorter gives way near the longer
  (`GuideField::steer`: its weight times 1 less the longer's); the guide density is eased from
  the curve out to two quads. Measured (`cumadh_remesh_quality`, 20 000 quads, adaptive density
  on): Head with guides 8.87 degrees mean edge angle to the curves and 1.03 times the unguided
  case's singularities (R3: 12.0 degrees, 1.40 times; R4's density with the old constraints 10.19,
  1.08), Skull 9.53 degrees and 1.08 times (R3: 11.2, 1.00): §2's guide row met on both. The
  angle is fragile: neighbouring settings (levels to 1, 2 or 4 quad sides, a firm band of 0 to
  0.75 quads, a peak weight of 0.9) gave 9.8 to 15 degrees without a trend, as QuadriFlow's
  integer solve moves; the singularity ratio stayed within 1.11 at three sides or finer. The
  headless guide test: 14.7 against 22.2 degrees (it checks a margin). `cumadh_smoke_guides`'
  guided golden (`guides_on.png`) no longer matches and needs a new signed-off pair; the
  unguided frame keeps uniform density, as signed off. Rework R6: the Skull's 9.53 degrees came
  from a cranium remeshed at 1.8 times its share, after its first solve failed in QuadriFlow's
  slope estimate (ADR-024 per-piece amendment). With that bounded the guided Skull is remeshed
  at its target (17 499 faces against 30 031, 16 s against 202) and measures 12.49 degrees and
  1.06 times: the guide row is met on the Head (8.87, 1.01) and missed on the Skull's angle.

### ADR-027: Windows packaging: WiX 5 MSI, per-machine, app-local runtime

**Status: accepted and implemented (2026-10-09, M6 installer slice).** PRD M6: "Installers:
signed MSI … Silent-install docs for lab", must "Fresh Windows 11 lab image: silent install,
launch, sculpt, save, reopen — scripted smoke test"; PRD §5 "MSI (silent-install capable) … no
network required". The users are students on managed Windows 11 lab fleets that IT deploys
with SCCM or Intune: per-machine and silent. User decision (2026-10-09): unsigned for now,
signing a later release step. The UpgradeCode and install layout are hard to change once
machines have the product installed. Code: `cmake/CumadhInstall.cmake`, `packaging/windows/`
(`cumadh.wxs`, `cumadh.ico`, `qt.conf`), `src/app/cumadh.rc`, `tools/package_windows.py`,
`tools/gen_icon.py`, `tools/msi_smoke.ps1`; user documentation `docs/user/install-windows.md`.

- **Staging through `cmake --install`.** The install rules lay out a flat, self-contained copy:
  `cumadh.exe` at the root with everything beside it, as in the build tree, so the app's one
  path lookup (`<dir of cumadh.exe>/assets`, `app/alpha_shelf.h`) is the same installed and built.
  Shaders (SPIR-V, `.spv.inc`) and translations (`.qm` under `:/i18n`) are compiled into the
  executable, so nothing else is found by path. The DLLs come from
  `install(RUNTIME_DEPENDENCY_SET)`: resolved transitively from `cumadh.exe`'s imports in the
  build output folder (the post-build step copies every DLL there) and Qt's bin folder,
  excluding System32, WinSxS, API sets and `vulkan-1.dll` (the GPU driver's). Qt's plugins
  are the two the build tree has always run with (`platforms/qwindows`,
  `styles/qmodernwindowsstyle`), and a `qt.conf` (`Prefix = .`, `Plugins = .`) stops an
  installed Qt looking in the build machine's prefix compiled into `Qt6Core.dll`. Third-party
  licence texts go to `licenses/` (vcpkg's `share/<port>/copyright`, the vendored libraries'
  files). Rejected: windeployqt (vcpkg's Qt at our baseline builds `qttools` with Linguist
  only, so there is none; adding the feature changes `vcpkg.json`, and it would ship plugins
  the tests never ran with); copying the build output folder (it holds test binaries).
- **Visual C++ runtime: app-local.** `InstallRequiredSystemLibraries` with OpenMP installs
  `msvcp140*.dll`, `vcruntime140*.dll`, `concrt140.dll` and `vcomp140.dll` (QuadriFlow's
  OpenMP, ADR-024) from Visual Studio's redistributable folder; the Universal CRT is part of
  Windows 10 and 11. Microsoft supports local deployment; the cost is that Windows Update does
  not service these copies, so each release ships the runtime of the toolset it was built with.
  Rejected: the VC++ merge modules (deprecated by Microsoft); the `vc_redist` bootstrapper
  (needs a WiX Burn bundle, a second package for IT to deploy, and an EXE instead of an MSI).
- **WiX Toolset 5, per-machine.** `Scope="perMachine"` (ALLUSERS=1) into
  `C:\Program Files\Cumadh`: an ASCII folder name, safe for every script and deployment tool,
  while the product name, shortcut and Add/Remove Programs entry say "Cumadh" (code page 1252).
  Files are harvested with WiX 5's `Files` element from the staging folder (no heat, no file
  list to keep in step); `cumadh.exe` alone is authored so the shortcut and file type can name
  it. Interactive installs use `WixUI_InstallDir` with the Apache-2.0 licence (LICENSE turned
  into RTF at build time). WiX is a build tool under MS-RL, never shipped (RESEARCH §5).
  Rejected: CPack's WIX generator (another layer over the same `.wxs`, with its own
  conventions for upgrade codes and UI); MSIX (lab tooling and silent `msiexec` deployment
  expect MSI; MSIX needs signing to install at all).
- **Identity and upgrades.** UpgradeCode `{B7BF5701-D4A3-41E7-8546-A462D09FA81E}`, generated
  once, never to change (a new one would install beside the old version instead of
  replacing it). ProductCode new per build. `MajorUpgrade` with `AllowSameVersionUpgrades`:
  any install replaces the installed copy, a same-version rebuild included (development
  builds; ICE61 warns about it, accepted), and a downgrade is refused. The MSI version is
  the CMake project version (major and minor below 256, patch below 65536, checked).
- **Shell integration, no custom actions.** A Start-menu shortcut (all users), the `.cumadh`
  type as ProgId `Cumadh.Project.1` whose open verb runs `cumadh.exe "%1"` (`main.cpp` opens a
  `.cumadh` argument as a project, any other file is imported), Add/Remove Programs icon from
  `cumadh.ico`. The shortcut's key path is an HKCU value because ICE38/43/57 treat the Start
  menu as profile data. Nothing runs at install time beyond Windows Installer's standard
  actions, and nothing needs the network.
- **Icon.** `tools/gen_icon.py` draws Cumadh's own icon (a shaded lump of clay) procedurally
  into `cumadh.ico`; `src/app/cumadh.rc` embeds it in `cumadh.exe` as `IDI_ICON1`, which Qt also uses
  as the default window icon.
- **Verification.** `tools/msi_smoke.ps1` installs silently, checks files, shortcut, file type
  and Add/Remove Programs entry, runs the installed `cumadh.exe` with only Windows' folders on
  PATH under `--smoke`, `--smoke-render`, `--smoke-concurrency`, `--smoke-tablet`,
  `--smoke-project` and the two-process `--smoke-workflow` / `--smoke-workflow-reopen` pair
  (import, Shift+D, Sculpt strokes, Save, quit; a second process opens the same `.cumadh` from
  the command line and compares a fingerprint of every level; added in M6 slice 2) (Qt test
  locations, so `%LOCALAPPDATA%\Cumadh` stays untouched, which it checks), then uninstalls and
  checks everything is gone. The run on a fresh lab image is TD-023 (its kit:
  `packaging/windows/sandbox`). Signing (Authenticode on `cumadh.exe` and the MSI, with a
  timestamp) is TD-024.

### ADR-028: autosave, crash recovery and the project migration hook

**Status: accepted (2026-10-09, M6 autosave slice).** PRD M6 deliverables "`.cumadh` project
format with versioned schema and migration hook" and "Autosave + crash recovery"; PRD §5
Stability; TD-003. Cumadh extension where Mudbox has no counterpart (MUDBOX_PARITY specifies no
autosave or recovery behaviour). The students this is for work on shared lab PCs where a crash,
a forced log-off or a killed process must not cost the session. Where autosaves live, what a
session marker means and how old files are upgraded are hard to change once users depend on
them. Code: `io/project/project_snapshot.h`, `io/project/project_migrate.h`,
`app/autosave_controller.h`, `app/recovery.h`, `app/recovery_dialog.h`,
`platform/crash_handler*.cpp`; tests `[migrate]`, `[autosave]`, `cumadh_crash_recovery`,
`cumadh --smoke-autosave`.

- **Migration hook** (`project_migrate.h`). After the manifest is read (under ADR-020's 64 MiB
  JSON cap) and its version checked, `migrateManifest` runs every step from the file's version
  to `kProjectFormatVersion`, oldest first. A step is `{from, summary, apply(json::Value&
  manifest, error)}`: it rewrites the manifest in memory to the next version and may refuse
  with a message. Steps read no entries, so reading stays bounded: a later format that changes a
  blob's layout bumps that blob kind's own version (ADR-020: kinds are versioned on their own)
  and its decoder reads both, while the manifest step renames or adds keys. **v1 to v2** removes
  any `uvControls` (format 1 defined none and a format 1 reader ignored the key, so a v1 file
  means what that reader read) and sets the version to 2. `guideCurves` is left alone: builds of
  the guides branch wrote it into version 1 files before the merge put it in v2, and it carries
  its own checks (ADR-026). `ProjectLoad::formatVersion` keeps the file's own version; Save
  writes the current one. Rejected: upgrade code spread through the reader as `if (version <
  n)` branches (the old "steps go here" note): they cannot be tested one at a time.
- **When an autosave is taken** (`AutosaveController`). A timer at the preference's interval
  (Preferences > General: on, every 5 minutes by default, 1-60, or off; `autosave/enabled`,
  `autosave/minutes`). A tick autosaves only when the scene has changed since the last autosave
  (history, materials, lights or visibility: the signals ProjectController's modified state
  follows), differs from its file (`ProjectController::isModified`) and has an object. When a
  stroke, level or layer command, undo, redo, project, export, remesh or Auto UV job is in
  flight (`MainWindow::sceneChangeRefused`), or an autosave is still being written, it retries
  in 15 s rather than waiting a whole interval.
- **A consistent snapshot without holding strokes up.** The snapshot is taken on the UI thread,
  which is where strokes and commands start, so none can start while it is taken; it also takes
  the viewport's mesh lock (`try_lock_for` 100 ms, else retry) against the render thread's
  start-up upload. `io::snapshotProject` copies only what a `.cumadh` stores: the base's positions,
  faces, corners, UVs and mask (not its adjacency), each level's detail, sculpt layers and
  freeze mask, the UV controls, guide curves that still match the base, materials, the light
  rig, the camera, bookmarks, and each paint layer as its UDIM images (`layerToImages`).
  Encoding, image compression and disk writes happen after the lock is released. Not copied: the
  levels' final positions, so autosaves carry no `finalHash` (the reader treats it as optional).
  That hash detects a different build's subdivision arithmetic; an autosave is written and read
  by the same build on the same machine, and the copy would add 12 bytes a vertex (0.5 GB at 41 M
  vertices) or a serial byte-wise hash under the lock (seconds in debug). The copy's size is
  estimated first (`estimateSnapshotBytes`); one larger than half the machine's available memory
  is skipped with a status message. The hold time and the write time are logged with each
  autosave (docs/STATUS.md has the measurement at a large level).
- **The same writer, written atomically.** `saveProject` is now "view the live scene, then write
  its entries"; an autosave is "copy, then write the same entries" (`io::writeProjectSnapshot`),
  so an autosave is an ordinary `.cumadh` that Open reads. It runs on its own thread
  (`runCatching`, no progress dialog, nothing modal) and goes through ADR-020's `<file>.tmp` and
  rename, so a crash mid-write leaves the previous autosave intact; the temporary file is flushed
  to the disk before the rename (`platform/file_sync.h`; amended at the review fix pass, F1), so
  a crash of the OS just after cannot leave a renamed copy with unwritten blocks. Undo, the clean marker and
  the window's modified mark are untouched. The status bar says "Autosaved <name> at <time>" or
  why it failed (it retries at the next tick).
- **Where the files live.** `<data>` is `QStandardPaths::AppLocalDataLocation` (%LOCALAPPDATA%\Cumadh
  on Windows), or the folder given by `--profile <dir>` (tests and manual checks run in a
  scratch profile, never in the user's; the preferences then live in `<dir>/config`):
  ```
  <data>/sessions/<session>.lock                   the running session (QLockFile)
  <data>/autosave/<session>/<scene>/scene.json      {"name", "source", "sourceModified" (ms)}
  <data>/autosave/<session>/<scene>/autosave-<sequence>.cumadh   000001, 000002, ...
  <data>/crashes/cumadh-<n>-<UTC time>-<pid>.dmp       Windows minidump (.txt report on POSIX); numbered, the last few kept
  ```
  `<session>` is the start time and the process id; `<scene>` is the file's base name and a hash
  of its absolute path, or `<name>-<n>` for an unsaved scene: its shown name, such as an
  imported mesh's, or `untitled` (n counts scene replacements in the session; QA pass 2026-10).
  Autosaves are numbered in their folder and ordered by that number, never by the
  clock (amended at the review fix pass, F2: a clock set back made fresh copies sort oldest). The
  last 3 autosaves of a scene are kept, the lowest numbers removed after each successful write;
  the last 10 crash files are kept. `--profile` covers every per-user location: preferences,
  hotkeys, brush presets and the user's stamp and stencil folders all go through
  `configDirectory()` (F3). An autosave never goes near the user's
  `.cumadh`: its path is always inside `<data>/autosave`.
- **Session marker and recovery** (`app/recovery.h`). At start-up a session takes a `QLockFile`
  in `<data>/sessions/` (pid, host and application name inside) and holds it. A clean exit
  (the window closed, Quit, or a scripted run's end) deletes the session's autosave folder, then
  unlocks, which removes the marker. A crash or kill leaves both. At the next start, every
  autosave folder whose session's marker is missing or stale (QLockFile: its process is gone, on
  this host) is orphaned; a stale marker is removed once found, so the orphaned folder is the
  record. Each orphaned scene is a recovery candidate. One whose source file has been saved
  since its last autosave is offered marked "older than your saved file" (`olderThanSource`);
  "saved since" means the file's time differs from the one `scene.json` recorded at the
  autosave, not that it is later than the autosave's time (F2). **Amended at the M6 review fix
  pass (2026-10-10):** such copies were deleted silently at start-up, which lost crash work when
  the user chose Later, then opened and saved the older file. Now no orphaned copy is deleted
  without the user's Discard, with one exception that bounds disk use on lab profiles: a marked
  copy whose newest autosave is more than `kOlderCopyKeepDays` (30) days old is deleted at
  start-up (logged). An unmarked copy, the only record of unsaved work, is never deleted
  unasked. Rejected: keeping marked copies forever (a copy the user has superseded would be
  offered at every start indefinitely, and at about 76 MB a copy at 6 M vertices that adds up on
  a lab profile); hiding marked copies from the prompt (the case above needs them shown). A candidate carries all its copies, newest first, and Recover opens the first that
  reads, so a copy left torn falls back to the one before it (F1). A session that cannot take its
  marker autosaves nothing and says so once in the status bar (F4). Scripted runs other than the autosave and crash tests take no session and
  offer nothing, so a crashed test cannot put a prompt in front of another.
- **The prompt** (`RecoveryDialog`, non-modal, shown once the window is up): "Cumadh did not close
  properly last time", a keyboard-navigable list of the copies (name, time), **Recover**
  (default), **Discard** and **Later** (Escape), every string `tr()`-wrapped, with accessible
  names. Recover asks Save / Don't Save / Cancel first if the current scene has changes, then
  opens the copy as an untitled scene called "<name> (recovered)", marked modified, with no file,
  so Save goes to Save As and the user's own `.cumadh` is only replaced if they choose it. The
  recovered folders are deleted at this session's clean exit (a crash meanwhile offers them
  again). Discard deletes the selected copy only, after a confirmation that names it (Cancel is
  the default and the Escape answer); the prompt stays open on the others and closes when none
  is left (amended at the M6 review fix pass: Discard deleted every listed copy without asking).
  Later keeps them for the next start.
- **Crash handler** (`platform/crash_handler.h`: `installCrashHandler(crashDirectory)`).
  Windows: the dump's path is built at install time; the unhandled-exception filter starts a
  helper thread that writes a minidump (`MiniDumpWriteDump` from dbghelp, a Windows system DLL:
  no new dependency; threads, stacks and the exception record) and waits for it (up to 30 s), so
  a stack overflow still gets one; then the stderr line as before, and Windows Error Reporting
  carries on. POSIX: the signal handler writes the same line to stderr and a short text report
  (the signal's name) to a file opened with async-signal-safe calls, then re-raises; the OS's
  core dump or macOS crash report stays the full record (TD-030). `cumadh --crash-test` autosaves a
  generated scene and faults on purpose; `cumadh_crash_recovery` (ctest, no GPU) runs it in a
  scratch profile, expects the abnormal exit, the dump and the stale marker, then runs
  `cumadh --recover-test`, which finds the orphaned copy, opens it without UI and compares every
  level bit for bit with the scene the first process autosaved.

### ADR-029: macOS and Linux packaging; no `.mud` import

**Status: accepted; implemented but unverified on macOS and Linux (2026-10-09, M6 packaging
slice 3).** PRD M6: "Installers: … notarised DMG, AppImage", must "macOS notarisation passes;
app launches on Apple Silicon and Intel", and "`.mud` import: should (evaluate feasibility from
public format knowledge only; if not feasible, document an OBJ + layer-export migration path)".
User decision (2026-10-09): prepare the DMG and notarisation scripts; the user runs them on a
Mac with their own Apple ID (no Mac here; CI paused for billing). The bundle identifier, the
layouts and the signing set-up are hard to change once machines have the app. Code:
`cmake/CumadhInstall.cmake` (per-layout destinations), `cmake/CumadhInstallMacOS.cmake`,
`cmake/CumadhInstallLinux.cmake`, `cmake/triplets/{arm64,x64}-osx-dynamic-package.cmake`,
`packaging/macos/` (`Info.plist.in`, `fixup_bundle.cmake`, `cumadh.entitlements`,
`MoltenVK_icd.json`, `qt.conf`, `cumadh.icns`), `packaging/linux/` (`cumadh.desktop`, `cumadh-mime.xml`,
`qt.conf`, `cumadh.png`), `tools/package_macos.sh`, `tools/package_linux.sh`, `tools/gen_icon.py`,
`src/platform/vulkan_environment_apple.cpp`, `src/app/alpha_shelf.cpp`; user documentation
`docs/user/install-macos.md`, `docs/user/install-linux.md`, `docs/user/moving-from-another-program.md`.

- **One install tree per platform, from `cmake --install`,** as on Windows (ADR-027): Windows
  flat (unchanged, its staged file list identical), macOS a `Cumadh.app` bundle, Linux an FHS tree
  that is an AppDir's `usr/`. The app finds its assets beside the executable, in the bundle's
  `Contents/Resources/assets` or in `<prefix>/share/cumadh/assets` (`defaultAssetsDirectory`, three
  candidates, no OS switch).
- **macOS: the bundle is assembled by install rules,** not by building `cumadh` as a
  `MACOSX_BUNDLE`, so the build tree and every ctest run stay as they were. `Info.plist` from a
  template (identifier `com.fiavaion.cumadh`, the CMake project version, `LSMinimumSystemVersion`
  from `CMAKE_OSX_DEPLOYMENT_TARGET` 14.0, the `.cumadh` type exported as
  `com.fiavaion.cumadh.project` conforming to `public.data` only, so Archive Utility leaves projects
  alone). The dylibs come from `RUNTIME_DEPENDENCY_SET` over `cumadh` and Qt's Cocoa and macOS-style
  plugins (`install(IMPORTED_RUNTIME_ARTIFACTS)`), resolved through their build-tree LC_RPATHs
  with vcpkg's `lib` as the fallback; the system's (`/usr/lib`, `/System/Library`) are left out.
  `packaging/macos/fixup_bundle.cmake` then points every reference into `Contents/Frameworks`
  via `@rpath`, deletes absolute LC_RPATHs, gives plugins `@loader_path/../../Frameworks`,
  fails on a library not in the bundle, and signs every Mach-O and the bundle ad hoc (Apple
  silicon runs no unsigned code, and `install_name_tool` voids the linker's signature).
  Rejected: macdeployqt (vcpkg's Qt has none, as with windeployqt); CMake's BundleUtilities
  `fixup_bundle` (its own library search, weak `@rpath` handling); CPack's DragNDrop generator
  (another layer; signing and notarisation happen outside it anyway).
- **Two DMGs, not a universal one.** `Cumadh-<v>-macos-arm64.dmg` and `-x86_64.dmg`, each a
  separate build in `build/macos-<arch>-package` with its own `vcpkg_installed` and a
  release-only packaging triplet that builds every library for macOS 14
  (`VCPKG_OSX_DEPLOYMENT_TARGET`) and finds the MoltenVK header in either Homebrew prefix. The
  x86_64 build uses the same triplet as host and target, so on Apple silicon its tools run under
  Rosetta 2 and vcpkg never cross-compiles. The script refuses a bundle with a Mach-O lacking the
  architecture or built for a later macOS than the plist declares. Rejected: universal binaries
  (vcpkg builds one architecture per triplet, so it would take two full Qt builds plus `lipo`
  over every dylib and plugin, and every user would download both); x86_64 only, under Rosetta
  (slower on the Macs most students have).
- **Vulkan bundled.** macOS has no Vulkan: `Contents/Frameworks` carries the Khronos loader
  (`libvulkan.1.dylib`) and MoltenVK (`libMoltenVK.dylib`), both Apache-2.0, from the LunarG
  Vulkan SDK (`VULKAN_SDK`; preferred: universal and built for old macOS versions) or Homebrew
  (`vulkan-loader`, `molten-vk`), overridable with `CUMADH_MACOS_VULKAN_LIBRARY_DIR`; configuring and
  building need neither, only an install stops without them. Cumadh's own
  `Resources/vulkan/icd.d/MoltenVK_icd.json` (`library_path` relative to the manifest,
  `is_portability_driver`) is where the loader looks inside a bundle. Qt opens the loader by its
  bare name, which `dlopen` never looks for in a bundle, so `prepareVulkanEnvironment()` sets
  `QT_VULKAN_LIB` to the bundled loader when that file exists and the user has not set the
  variable. Rejected: MoltenVK alone as the "loader" (works, but no layers and off the Khronos
  portability path); a system-wide Vulkan SDK (students cannot install one on managed Macs);
  vcpkg (no MoltenVK port at our baseline, and `vulkan-loader` is in `vcpkg.json` for Linux only;
  changing that needs the user).
- **Signing and notarisation** (`tools/package_macos.sh`): every library and plugin, then the
  app, with `codesign --options runtime --timestamp` and the Developer ID the user names (never
  `--deep`); entitlements deliberately empty (no JIT: MoltenVK compiles through Metal; no
  `disable-library-validation`: every library is in the bundle under the same Team ID); the DMG
  (`hdiutil`, Cumadh.app plus an Applications link, ASCII volume name) signed too; `xcrun notarytool
  submit --wait` with a keychain profile (credentials never pass through the script; Apple's log
  saved on rejection); `xcrun stapler staple` on the DMG; verified with `spctl --assess` for the
  DMG and the app and by `cumadh --smoke` from the mounted image. `--ad-hoc` makes a local test
  build, `--dry-run` prints the commands. QuadriFlow stays single-threaded on macOS (no libomp,
  TD-015).
- **Linux: an AppImage by linuxdeploy.** The install rules lay out `bin/cumadh` with a `qt.conf`,
  Qt's xcb plugin in `plugins/platforms`, the desktop entry, a 256 px icon and the
  `application/x-cumadh` MIME type (a subclass of `application/zip`); linuxdeploy adds the libraries
  `cumadh` and the plugin need (`--deploy-deps-only` for the plugin) except those on its exclude list
  and the Vulkan loader, which must be the system's (it finds the GPU driver's ICD); AppRun is
  linuxdeploy's link to `usr/bin/cumadh`, as nothing needs setting first. The script then checks
  that every ELF file in the AppDir resolves without the build machine's folders. The glibc
  baseline is the build machine's. Rejected: linuxdeploy-plugin-qt (needs the shipped Qt's
  `qmake` and picks its own plugin set); bundling the Vulkan loader; Flatpak, Snap or
  distribution packages (a store runtime or per-distribution work; the PRD names AppImage).
- **No `.mud` import.** `.mud` is Mudbox's undocumented binary format: Autodesk publishes no
  specification and no SDK reads it, and no open-source reader exists, so the only route would be
  reverse engineering, which CLAUDE.md excludes. Instead `docs/user/moving-from-another-program.md`
  documents the path through files both programs read, limited to what Cumadh does today: import the
  highest level as OBJ (keeps shape, UVs and so the textures, which load into material channels
  as EXR/TIFF/PNG), or import it and Remesh with levels rebuilt (levels back; new topology and
  UVs). The gaps (a mesh as a level of an open model, a mesh or displacement map as a sculpt
  layer, an image as a paint layer, PSD, texture transfer between UV sets) are TD-039.
- **Verification so far.** Windows: debug build and full ctest; `tools/package_windows.py`
  rebuilt the MSI with an identical staged file list. The macOS and Linux install rules were run
  in a throwaway Linux container with stand-in Qt plugin targets and fake `otool`,
  `install_name_tool` and `codesign` (layouts, `Info.plist`, licence texts, the fix-up's
  commands and its failure on a missing library); both scripts pass `bash -n`, shellcheck and a
  dry run under bash 3.2 (macOS's); the plists and XML parse. Nothing has run on a Mac or built
  on Linux: TD-035 (macOS) and TD-036 (Linux) hold the exact commands.

### ADR-030: The user guide as Markdown shown in the app; the first-run tutorial

**Status: accepted (2026-10-09, M6 tutorial slice).** PRD M6 deliverable "User docs (mdBook or
similar), first-run tutorial scene" and must "A student who knows Mudbox completes the tutorial
scene without documentation (usability test, n ≥ 3)". The guide's format and install location,
and the first-run flag, are hard to change once lab images and students' settings carry them.
Code: `src/app/help/` (`docs_locator`, `help_browser`, `hotkey_sheet`, `tutorial_steps`,
`tutorial_controller`, `tutorial_dock`), `src/app/main_window_help.cpp`,
`src/app/smoke_tutorial.cpp`, `cmake/CumadhInstall.cmake`, `cmake/CheckHotkeysDoc.cmake`,
`tools/gen_tutorial_scene.py`, `assets/tutorial/`, `docs/user/`, `tests/app/`.

- **The guide is plain Markdown in `docs/user/`, shown by Qt.** Help > User Guide (F1) and Help >
  Hotkeys open a non-modal window (`HelpBrowser`, a `QTextBrowser` reading the `.md` files as
  Markdown), so the guide works offline on a lab machine and is the same text as the repository.
  Rejected: mdBook (a new tool the dependency freeze would have to admit, and HTML that the app
  would still need a browser for); Qt Help / Assistant (qttools is built with Linguist only,
  LESSON-BUILD-024, and `.qch` needs a build step); a web page (labs may be offline). English only
  for now (TD-041).
- **Installed beside the assets, found the same way.** `docs/user/` goes to `<exe>/docs`
  (Windows and every build tree, by a post-build copy), `Cumadh.app/Contents/Resources/docs` and
  `<prefix>/share/cumadh/docs`; `findDocsDirectory` tries the three relative to the executable (the
  folder must hold `index.md`) and falls back to the source tree, as `defaultAssetsDirectory`
  does. The MSI picks the folder up with the rest of the staging tree (`package_windows.py`
  requires `docs/index.md` and `docs/hotkeys.md`).
- **The hotkey cheat sheet is generated.** `cumadh --write-hotkeys-doc <file>` builds the main
  window without showing it or starting Vulkan and writes every registered command's default key
  by menu, with a column against MUDBOX_PARITY §8; the ctest `cumadh_hotkeys_doc_is_current` fails
  when `docs/user/hotkeys.md` differs. Keys that are platform standards (Quit) are described in
  words so the page is one file for all systems.
- **The tutorial watches real state.** Eight steps (navigate; Sculpt brush size and strength;
  a mirrored stroke; a new level and a level step; a layer with a stroke and a new opacity;
  freeze; paint; save), each judged from a Qt-free `State` snapshot against the snapshot taken when
  the step began (counters only grow, so one action completes at most one step). The controller
  fills the snapshot only when the app is idle (no stroke, level job, undo or project job; the
  scene is read on the UI thread then, ADR-011) and counts camera changes as navigation only while
  a mouse button is held or just after a wheel turn, so framing on import is not a tumble. The
  panel never takes the keyboard focus by itself, and its buttons take it from Tab only, so the
  steps' single-key hotkeys (B, M, X, P, Space) keep reaching the window.
- **The tutorial scene is a generated, shipped OBJ** (`assets/tutorial/tutorial_head.obj`,
  `tools/gen_tutorial_scene.py`): the remesher's test head with UVs, so painting needs no Auto UV
  step. Rejected: a shipped `.cumadh` (binary, regenerated on every schema change); generating the
  head in the app (no UVs without running Auto UV).
- **First run is a flag in `preferences.ini`** (`tutorial/firstRunDone`), set when the tutorial
  starts on a launch with no file argument; Help > Start Tutorial runs it again (resuming a
  closed, unfinished tutorial; Restart begins again after offering to save). Scripted runs use
  Qt's test locations, so the smoke never touches a user's flag.

Verified: `cumadh_app_tests` (step rules, the three layouts, every link in the guide resolving,
every page reachable from the index, the guide window following each link), the hotkey-sheet
ctest, and `cumadh --smoke-tutorial` (gpu): first run, the panel's names and the window's keyboard
checks with the panel shown (`smoke_ui_checks.h`), Skip and Back, all eight steps through real actions and synthetic input, the last page, and every page
the index links to opened from Help > User Guide in the build tree.
### ADR-031: a displacement or vector displacement map imported as a sculpt layer

**Status: accepted and implemented (2026-10-10, M6 slice: displacement import).**
MUDBOX_PARITY §6 lists "Displacement Map → Sculpt Layer" (a scalar or vector map applied back
to a level as a new layer) as a must, and it is the cheapest of the Mudbox migration gaps
(TD-039; user decision 2026-10-10). What surface a map is read against, in which frame, and how
seams and levels are treated decide whether Cumadh's own maps and Mudbox's come back as the detail
they hold; they are hard to change once users rely on imported layers. Code:
`src/bake/displacement_layer.{h,cpp}` (the offsets and the `ImportLayerCommand`),
`src/io/image/image_tiles.{h,cpp}` (one image or a UDIM set within a memory budget),
`src/app/displacement_import_{controller,dialog}.{h,cpp}` (Mesh > Import Displacement Map as
Layer…); tests `tests/bake/displacement_layer_test.cpp`, `tests/io/image_tiles_test.cpp`, and
`cumadh --smoke-project` steps 6.

- **The inverse of extraction, with its conventions (ADR-016, ADR-017).** The map is read against
  the surface it was extracted against: level B ("Map made on level", 0 by default, as Mudbox
  and Cumadh extract) subdivided to the chosen level L by Cumadh's own Catmull-Clark, UVs smoothed or
  linear as at extraction (`buildTargetSurface`). That surface has level L's topology vertex for
  vertex (checked: corners equal), so each vertex reads the map at its own UVs; no ray casting
  and no search distance.
- **Per corner, then per vertex.** Each corner reads its face's UDIM tile (the tile its UV
  centroid lies in, as extraction chose tiles) bilinearly between texel centres, clamped at the
  tile's border; v = (value − midpoint) × scale per channel. Scalar: d = v × N, N the surface's
  unit angle-weighted vertex normal (the normal extraction measured h along). Vector:
  `decodeVectorDisplacement` in that corner's frame (its MikkTSpace tangent and sign and the
  vertex normal for Absolute Tangent; its first triangle's dP/du, dP/dv for Relative Tangent;
  Object as is; World through the object's transform, which in Cumadh is the identity, so the
  dialog offers "object or world"). Channel order is ADR-017's (red tangent, green normal, blue
  bitangent: Mudbox's layout); no swizzle or flip options yet (TD-051).
- **Seams: the mean of the sides.** A vertex's distinct (UV, tile) corners are averaged; inside an
  island all corners share one UV and that one value is taken as is (no rounding from averaging
  equal values). Rejected: the first corner only, as Cycles displaces (order-dependent, and it
  ignores the other side's padding); per-corner positions (a layer has one offset per vertex).
- **Additive layer in the level's own frame.** The world displacement d becomes the new layer's
  offset `frames[v].toLocal(d)` (ADR-008/ADR-013), so final' = final + d: on a level whose
  lower levels and base detail are untouched (the migration case) that is exactly P + d, the
  extracted surface; on a sculpted model the map's detail is added to what is there and rides
  with lower-level edits like any layer. Rejected: an absolute layer (final' = P + d whatever is
  there: it would silently cancel existing detail, and a layer that depends on the rest of the
  stack at import time is not what Mudbox's layers are).
- **Values as stored.** No colour space conversion (an 8-bit map tagged sRGB still reads v / 255:
  displacement is data); the first channel of a scalar map, the first three of a vector map;
  NaN and infinite samples read as 0 and are counted; corners on tiles with no image add
  nothing and vertices left without any map are counted and reported.
- **Memory.** `io::readImageTiles` opens every tile's header and sums the samples before reading
  any pixels; over the budget (4 GiB, `Image::kMaxBytes`, the bound one image already has) the
  map is refused with what it needs. The target surface at level L costs what extraction's does
  (no pre-check yet, TD-050).
- **Undo and threads.** The offsets are computed in a cancellable background job under the mesh
  lock, which they only read (batches of 65 536 vertices on up to 16 threads, each vertex written
  by one thread, so the layer does not depend on the thread count). The layer is added by one
  `ImportLayerCommand` (a `LayerCommand`: it holds the layer while undone, restores its id on
  redo, recomputes exactly the layer's non-zero vertices) run through
  `LevelController::runLayerCommand`, and becomes the current layer.
- **Measured** (`displacement_layer_test.cpp`, the ADR-016 validation asset at level 3, maps of
  1024 × 1024, re-imported onto the same base without detail): Absolute Tangent max 0.0062 %, RMS
  0.0018 % of the bounding-box diagonal; Object 0.0064 % / 0.0018 %; scalar (detail along the
  normal, raw and normalised maps) 0.0060 % / 0.0019 %; Relative Tangent 0.33 % / 0.040 % (its
  frame is per triangle, so texels near an edge blend values written in two frames, which no frame
  at a vertex decodes exactly; within PRD M4's 0.5 %, held to it). Bars: 0.05 % max and 0.01 % RMS
  (0.5 % and 0.05 % for Relative Tangent). Maps written by Mudbox itself are not yet checked
  (TD-052).

### ADR-032: latency-oriented viewport pacing: MAILBOX, self-paced, one frame in flight while stroking

**Status: accepted (2026-10-10, M6 final regression fix).** ADR-006 kept FIFO presentation with
two frames in flight and let present pace the render thread. The final regression audit found
both latency musts failing end to end on the work desktop (RTX 5070 Ti, 120 Hz screens):
`cumadh --bench-stroke 5000000` pen sample to frame submitted p95 32.6-42.9 ms (PRD M2: 16 ms;
the stroke worker's own part 6.3-12.6 ms) and `cumadh --bench-paint 1000000` p95 33.5-41.8 ms at
spacing 0.1 (PRD M4: 32 ms; the GPU paint job about 1 ms). The time went to the render thread
waiting on the display (`renderThreadWaitMs` p95 28-35 ms): a patch that arrives while the
thread is blocked in a FIFO present or acquire, or just after it latched the frame's patches,
waits for the display to release an image, and the earlier PASSes were measured on a 165 Hz
laptop. Lab PCs have 60 Hz monitors, where FIFO's wait doubles. The pipeline's pacing is
hard to change once users and tests rely on it, so this is decided here. Code:
`src/gpu/swapchain.{h,cpp}` (present mode), `src/app/viewport/frame_pacer.{h,cpp}` (the policy,
unit tested in `tests/app/frame_pacer_test.cpp`), `src/app/viewport/render_thread.cpp` (the
loop), `src/app/viewport/vulkan_viewport.cpp` (the refresh rate and the test switches).

Options weighed (each feature-detected; Vulkan's FIFO is the one mode every device has):
- **MAILBOX (chosen where offered).** The display shows the newest finished frame at each
  refresh and drops older ones: no tearing, and neither present nor acquire waits for the
  display (with at least three images; a surface that allows only one or two gets FIFO). A
  patch is drawn as soon as the thread is free and is
  on screen at the next refresh after its frame finishes. Offered by NVIDIA, AMD and Intel on
  Windows, and by Mesa on X11 and Wayland; not by every MoltenVK version, hence the fallback.
  Its cost: frames that finish between refreshes are drawn and thrown away, so the thread must
  pace itself (below).
- **FIFO (the fallback).** Kept exactly as before for presentation, plus the one-frame-in-flight
  rule while stroking. On a surface without MAILBOX (expected: macOS through MoltenVK) latency
  stays display-bound, about one to two refresh periods of waiting (TD-066).
- **IMMEDIATE (rejected as a default, available as a test switch).** Lowest latency, but it
  tears on Windows whenever the window is promoted to independent flip, which an art
  application cannot show. Whether MoltenVK's IMMEDIATE tears in a composited macOS window is
  unverified (TD-066).
- **`VK_KHR_present_wait` with present ids (not used).** It lets FIFO wait until the previous
  frame is on screen and then latch just in time, cutting FIFO's queue to one frame. It helps
  only the FIFO fallback, needs two device extensions and their features, and is absent from
  MoltenVK, the one platform expected to fall back. Revisit with TD-066 if a FIFO-only platform
  matters.
- **Frames in flight.** Two let the CPU record a frame while the GPU draws the previous one
  (throughput when navigating a heavy scene). While pen input is arriving (a vertex or texture
  patch or a paint job carrying a pen-sample time, within the last 100 ms) the thread waits for
  every earlier frame before it latches and records, so the newest patch is never queued
  behind a frame that cannot show it. The CPU part of a frame is a fraction of a millisecond, so
  the GPU idles very little.
- **Late latching.** After the waits (pacing, fences, acquire) and right before recording, the
  thread takes the patches, texture patches and paint jobs that arrived meanwhile (as before)
  and now also the newest camera and brush cursor, so the ring under the pen and the patch it
  made are drawn in the same frame.
- **Self-pacing under MAILBOX (and IMMEDIATE).** Nothing is drawn unless something changed (the
  existing frame requests); when something did, a frame starts at most twice per display
  refresh (`FramePacer::kFramesPerRefresh`; the UI thread hands over its screen's refresh rate,
  60 Hz assumed when the screen reports none). Twice rather than once because frames are not in
  phase with the display: a frame started the moment a patch arrives is on screen one refresh
  later, where one held back for a whole period may miss it. An idle viewport draws nothing, as
  before; a stroke draws at most 2 x refresh (3 x since the amendment below; at a 200 Hz pen,
  usually the batch rate). The
  refresh rate is handed over again when the window moves to another screen.
- **Precise pacing waits on Windows (review B1, 2026-10-10).** The pacing wait is a condition
  variable waiting 4.2 ms (120 Hz) or 8.3 ms (60 Hz), and Windows wakes waiting threads on its
  timer interrupt, every 15.6 ms unless the process asks for 1 ms: measured without the request,
  4.2 ms waits took 15 ms (a 64 fps cap, judder at 60 Hz, and the latency musts lost). On the
  work desktop NVIDIA's Vulkan driver asks for 1 ms itself, which hid this; since Windows 10 2004
  another process's request no longer counts, and Intel or AMD lab drivers need not ask. So the
  render thread holds `platform::TimerResolutionRequest` (`timeBeginPeriod(1)`; nothing to do on
  macOS and Linux, which wake on time) while it paces its own frames and a frame is due, and
  lets it go one second after the last frame, so an idle viewport keeps the default resolution
  and its power use. Rejected: a high-resolution waitable timer for the pacing wait. It does not
  touch the process's resolution, but the wait must end early when a patch, job or stop
  arrives, which a condition variable gives and a timer handle would only give through Windows
  waits on the render thread itself (against CLAUDE.md's platform rule) or a new platform wait
  primitive replacing the thread's condition variable. Checked by
  `tests/platform/timer_resolution_test.cpp` with no GPU driver loaded: 200 paced 4.17 ms waits,
  median 5.2 ms with the request held (bar 7 ms) and 15.1 ms without (the hidden
  `[timer-resolution-baseline]` case). MSVC rounds the wait to whole milliseconds, so frames start
  at most about every 5 ms (120 Hz) or 9 ms (60 Hz).
- **Test switches.** `--present-mode auto|fifo|mailbox|immediate` (auto: MAILBOX where offered,
  else FIFO; an unavailable choice falls back to FIFO and says so) and `--pace-hz <hz>` (pace as
  if the screen ran at that rate) apply to any run, so the benchmarks can measure the old path
  and a 60 Hz lab monitor's pacing on a faster screen. `--bench-screen <index|name>` picks the
  screen the latency benchmarks measure on (default: the fastest). The benchmarks report the
  present mode, the screen and the render thread's stages in their JSON. Their synthetic pen
  ticks from a thread sleeping on a high-resolution waitable timer (`BenchPenClock`,
  `platform::preciseSleepUntil`), not a `Qt::PreciseTimer`, which on Windows is a multimedia
  timer that raises the whole process's timer resolution and so would hide a pacing wait that
  oversleeps (review B1). On the work desktop the NVIDIA driver still raises it, so there the
  benchmarks cannot show the difference; the unit test above does.
- **Measured** (work desktop: RTX 5070 Ti, a 4 k screen at 120 Hz, release, three clean runs each,
  no other `cumadh.exe` running; pen sample to submission of the frame that shows it, p95 in ms):

  | Benchmark | Before (FIFO, 2 in flight) | After (MAILBOX, paced, 1 in flight while stroking) | After, paced as 60 Hz (`--pace-hz 60`) | After, forced FIFO |
  |---|---|---|---|---|
  | `--bench-stroke 5000000` (PRD M2: 16) | 24.0 / 24.0 / 29.8 | **9.3 / 9.2 / 9.2** | 13.5 / 13.2 / 13.6 | 30.8 / 30.2 / 29.9 |
  | `--bench-paint 1000000`, spacing 0.1 (PRD M4: 32) | 28.0 / 32.0 / 32.2 | **5.9 / 5.7 / 6.1** | 10.2 / 10.0 / 10.1 | 27.8 / 28.2 / 27.9 |
  | `--bench-paint 1000000`, spacing 0.25 | 28.4 / 30.0 / 27.7 | 5.6 / 5.6 / 5.6 | | |

  The stroke worker's part is unchanged (sample to patch p95 5.1-5.3 ms); the render thread's
  wait fell from p95 20-27 ms to 5.2 ms (9.2-9.3 ms paced as 60 Hz: the pacing interval is
  8.3 ms). Under FIFO the wait is in the fences, not in present or acquire: the driver
  (NVIDIA, Windows) hands out images at once but signals them three to four refreshes later, so
  a frame's GPU work, and with it the next frame, waits on the display; one frame in flight does
  not shorten that queue, only `present_wait` would (TD-066). Undo bit-exact and no validation
  errors in every run. Frame rate (PRD M1, `--bench-render --bench-generate 20000000`):
  off-screen 568-572 fps before and after; on screen 60.3 fps before (FIFO at 120 Hz), 108.7-109.8
  after (the benchmark asks for the next frame when one is presented). The picture reaches the
  screen at the next refresh after its frame finishes, at most one refresh later.
- **Measured again after the review fix pass** (timer resolution request, `BenchPenClock`; same
  desktop, release, three clean runs each after 30 s with no other `cumadh.exe`; p95 ms):

  | Benchmark | 4 k at 120 Hz, MAILBOX | Real 60 Hz screen (`--bench-screen 0`), MAILBOX | Real 60 Hz, forced FIFO |
  |---|---|---|---|
  | `--bench-stroke 5000000` (16) | 8.7 / 8.6 / 8.5 | 12.7 / **18.2** / 12.6, then 12.7 / 12.7 / 12.7 | 21.1 / 20.3 / 20.9 |
  | `--bench-paint 1000000`, spacing 0.1 (32) | 5.7 / 5.4 / 6.1 | 10.1 / 10.0 / 10.1 | 18.8 / 19.1 / 19.3 |

  At 60 Hz the render thread's wait is p95 9.0 ms, the pacing interval (8.3 ms, 9 ms after MSVC
  rounds the wait); frames start every 8.9-9.0 ms (p50), so the wait is not oversleeping. The
  one 18.2 ms run had the stroke worker's own part doubled (sample to patch p95 10.4 ms against
  4.6-4.7 in the other five), with the render thread's wait unchanged; three more runs gave
  12.7 ms each. So at 60 Hz the stroke must passes with about 3 ms to spare on this CPU, and a
  slower lab CPU's worker eats into that (TD-067). Frame rate: 20 M triangles off screen 592.5
  fps, on screen 201 fps (paced at 120 Hz, now exactly). Undo bit-exact, 0 validation errors.
- **Amendment (2026-10-10, final integration): three frame starts per refresh while stroking.**
  At a real 60 Hz the two-per-refresh wait took about 9 ms of the 16 ms stroke budget (above),
  leaving about 3 ms for a lab CPU's slower stroke worker. While pen input is active (the same
  100 ms window that keeps one frame in flight) the pacer now allows three frame starts per
  refresh (`FramePacer::kFramesPerRefreshStroking`; 5.6 ms between starts at 60 Hz, 6 ms after
  MSVC rounds the wait); two otherwise, and nothing drawn when nothing changed. The cost is
  bounded and only while the pen moves: at most three frames a refresh (about 180 fps on a
  60 Hz screen under MAILBOX, measured 163-165 fps: frames start every 6.1 ms p50), most of
  them dropped by MAILBOX, each a light frame on the GPU. Under FIFO nothing changes (present
  paces). Checked: `tests/app/frame_pacer_test.cpp` "three frame starts per refresh while a
  stroke is under way". Measured on the real 60 Hz screen (`--bench-screen 0`, MAILBOX,
  release, three clean runs each, no other `cumadh.exe` for 30 s; p95 ms): `--bench-stroke 5000000`
  **9.9 / 10.0 / 9.8** (was 12.6-12.7; the render thread's wait p95 6.1-6.2 ms, the stroke
  worker's part 4.6 ms), `--bench-paint 1000000 --bench-strokes 10 --bench-spacing 0.1`
  **7.1 / 7.2 / 7.3** (was 10.0-10.1); undo bit-exact, 0 validation errors. Idle (the app
  open, nothing changing, 30 s, `--profile` scratch): 0 ms of CPU, as before.

### ADR-033: the project is renamed from Cré to Cumadh; files from before still open

**Status: accepted and implemented (2026-11-25, user decision: full rename).** The product
was called Cré (Irish: clay); the repository was always `Cumadh` (Irish: shaping, forming).
The user chose one name everywhere. What is hard to reverse is what Cré wrote to users'
disks, which PRD D11 says must keep reading.

- **Everything Cumadh writes uses the new name.** Namespace `cumadh::`, CMake targets
  `cumadh_*`, macros `CUMADH_*`, the executable `cumadh`, translations
  `translations/cumadh_*.ts`, project files `.cumadh`, every JSON settings file's
  `"format"` as `cumadh-<kind>` (project, hotkeys, navigation scheme, lights, material,
  paint channel, alpha library, brush library, brush preset, stroke fixture) and the project
  blobs' magic `CMDB`.
- **Everything Cré wrote still reads.** Readers compare format names with
  `json::isFormatName` (`core/json/format_name.h`), which accepts `cre-<kind>` for the same
  kind; project blobs accept the `CREB` magic; File > Open lists `*.cre` beside `*.cumadh`.
  Save writes an opened `.cre` file in place (in the new format, still under its old name);
  Save As suggests the `.cumadh` name. Tests: `tests/io/project_test.cpp` "a .cre project
  saved before the rename", `tests/core/json/json_test.cpp` "format names".
- **Not carried over:** preferences. `QApplication::applicationName` is now `Cumadh`, so
  settings live in `%LOCALAPPDATA%\Cumadh` (macOS `~/Library/Preferences/Cumadh`, Linux
  `~/.config/Cumadh`); a Cré install's preferences, recent files and hotkeys are not
  migrated. Nothing has shipped, so no lab machine has any; revisit only if a pre-rename
  build was ever deployed. Old records naming throwaway Docker containers and scratch folders
  (`cre-m4-...` in `docs/STATUS.md`) keep their real names.
- **Rejected:** keeping `cre` as an internal name (namespace, targets, file format) beside a
  new display name. Two names for one thing is what this change removes; the cost of the
  full rename is one mechanical commit.

### ADR-034: Auto UV "few seams": one chart per piece, few seams off the face, painted density

**Status: accepted and implemented (2026-12-02, fix request C-004; amends ADR-025).** FiavaionTuts
found that Auto UV cuts the tutorial head into 8 charts with seams across the face (23.9 units of
seam, 8.8 of it on the front) and asked for one piece with few seams. The owner widened it to
"results like ZBrush's UV Master: attract, protect, and areas of more and less density; for a
head, no seams on the face, a denser layout there, and the back of the head less dense, with the
seams". Owner decisions (2026-12-02): meshes with limbs ship with a fallback to xatlas's charts
(costed debt, TD-093); the PRD M5 must ("stretch within xatlas defaults") keeps testing the
Charts method, few seams has its own bounds; "Keep seams off the front" is on by default;
density is painted only (no automatic density from curvature or view). Code:
`src/uv/few_seams.h`, `src/uv/flatten.h`, `src/uv/unwrap.cpp`; tests
`tests/uv/few_seams_test.cpp`.

- **Methods.** `UnwrapOptions::method`: **Few seams** (the default) or **Charts** (ADR-025's
  xatlas pass 1). Pass 2 (orientation, packing, symmetry, UDIM tiles) is shared.
- **Cut.** Per piece (faces joined across edges that are not forced seams): every edge gets a
  cost, its length times a multiplier `2^(-3 x strength x mean(attract - protect)) x (1 + 8 x
  max(0, mean normal.z))` (the second factor only with "Keep seams off the front": the Front
  view looks at +Z, a model's face by Cumadh's convention). The cut graph is the edges a
  maximum-cost spanning tree of the dual graph does not cross, with dangling branches pruned
  (so the seams are the cheap edges that still make the piece a disk, and painted seams are
  always in it). A closed genus-0 piece has no cut left: it is opened along the cheapest path
  between its two farthest points.
- **Flatten** (`flatten.h`). LSCM (two border points pinned; Tutte on a circle if it fails),
  rescaled to the surface's area, then ARAP (local/global, cotangent weights, one SparseLU
  factorisation per chart) with a flip-safe line search tried when the whole steps flip a
  triangle. Each triangle's target is its own shape at its density (below).
- **Cone cuts.** While the chart is stretched (ARAP L2 stretch over 1.10, or anything flipped),
  the point LSCM squeezes most (largest -log area ratio, at least 8 % of the piece's extent from
  the border, scored down by its seam cost) is cut to the border along the cheapest path; the
  cut is kept if LSCM's mean log area error drops by at least 1 %, up to 12 cuts a piece (24
  tries).
- **Validation and fallback.** A chart is kept if it has no flipped triangle, no overlapping
  triangle pair (`uv_metrics` at the packing scale) and L2 stretch at most 1.5. The faces of any
  other chart get xatlas's charts (in the same unwrap, `UnwrapResult::fallbackFaces`); a mesh
  few seams cannot chart at all (an edge on three faces) falls back whole
  (`UnwrapResult::fallback` says why, and the app's status line and log say so).
- **Density.** A fourth painted mask, **Density** (`UvControls::density`, Mesh > UV > Density,
  stored as the optional key `"density"` in `.cumadh` v2's `uvControls`: older v2 builds skip a
  key they do not know, so no version bump). A vertex's texel density factor is
  `densityStrength^paint` (strength 1 to 4, default 2: fully painted, twice the texels per unit
  length); with symmetry the larger of a vertex's and its mirror's. Few seams scales each
  triangle's flattening target by its corners' mean factor; xatlas's charts are scaled whole by
  their area-weighted mean factor. Measured (tutorial head, density on the +Z-facing vertices,
  strength 2): fully painted faces get 2.35 times the UV area per surface area of unpainted ones
  with few seams and 2.28 with Charts (4 at most: ARAP blends the scale across the paint's edge,
  Charts averages it over a chart).
- **Packer fix (changes ADR-025's output for large charts).** xatlas's packer silently scales
  down a chart bigger than the tile; the density search took that as a fit, so the density
  reported was too high and the chart smaller than asked. `uv_pack.cpp` now sums the packed
  area and treats a packing more than 3 % short as not fitting. The texel density reported for
  few seams is measured (UV area over density-weighted surface area), since ARAP does not keep
  the area exactly.
- **Measured** (debug build, this PC; few seams against Charts): tutorial head (1 536 faces) 1
  chart against 8, seam 3.94 against 23.9 (front 0.36 against 8.8), L2 stretch 1.094 (1.005),
  p99 1.53 (1.18), 0 overlaps, 1.2 s (1.0 s); cube 1 chart against 6, seam 6 against 24. Head,
  Dog, Male Body, Hand and Torus from `assets/starters` fall back whole to xatlas's charts
  (L2 1.58 to 4.3, or overlaps), with the same result as Charts, after up to 15 s more in debug
  (Male Body 19.7 s against 4.1 s). Protect and attract steer it (front rule off: front seam
  3.06 unsteered, 0.36 with the front protected; back seam 0.36 unsteered, 3.01 with the back
  attracted).
- **Limits** (TECHNICAL_DEBT TD-093, TD-094): a piece with limbs (an animal, a body, a hand)
  stretches too far as one chart and gets xatlas's charts, so few seams helps heads, simple
  shapes and pieces; with symmetry the unwrapped half's border runs along the centre line, so a
  seam runs down the middle of the face; one chart cannot be spread over several UDIM tiles, so
  more tiles add no texels to a one-chart model.
- **Rejected.** xatlas with fewer, larger charts (`maxCost` 8, 16, 32 and the other chart
  options barely lowered the chart count and kept seams on the face). Tutte as the start
  (collapses limbs to slivers that ARAP cannot open). Cutting by stretch (the unbounded measure
  cut slivers forever) instead of the bounded squeeze. A third-party parameterisation
  dependency: Eigen is already vendored by vcpkg for QuadriFlow (RESEARCH, MPL-2 only).

### ADR-035: viewport view modes: flat shading, a matcap library, screen-space AO and cavity

**Status: accepted and implemented (2026-12-03).** The owner asked for "view modes, flat
shaded, lit, AO, wireframe, etc" (MUDBOX_PARITY §10: "Matcap (with library)", "Viewport
filters: Ambient Occlusion (SSAO) ... Cavity (should)"; §6 above: "SSAO optional pass"). Code:
`src/render/matcap.h`, `src/render/viewport_filters.h`, `src/render/renderer.cpp`,
`shaders/mesh.frag`, `shaders/viewport_filters.{comp,vert,frag}`;
`src/app/view_modes_controller.h`, `src/app/viewport_filters_dock.h`,
`src/app/view_settings.h`, `src/app/main_window_view_modes.cpp`. Tests:
`tests/render/matcap_test.cpp`, `tests/app/view_settings_test.cpp`, and the `--smoke-pbr`
steps `view-*` (`src/app/smoke_pbr_view_modes.cpp`). User guide: `docs/user/viewport.md`.

- **Shading modes.** `render::ShadingMode` is Matcap, Lit or Flat. Flat is the matcap
  pipeline with a push-constant switch (`freezeOverlay.z`): `mesh.vert` passes the view-axes
  position and `mesh.frag` takes the facet normal from `cross(dFdy, dFdx)` and shades it with
  a GLSL copy of the Clay matcap's lighting, so each triangle is one tone in the clay colour.
  No geometry is duplicated, and the freeze tint, its stripes, the wireframe and the stencil
  overlay work as in the other modes. In the interface the three are an exclusive group
  (View > Shading, the panel's radios); `L` still toggles Lit (back to Matcap); Flat and
  Matcap have remappable commands with no default key.
- **Matcap library.** `render::MatcapStyle` Clay, Red Wax, White Porcelain, Dark Slate and
  Cavity Grey, each a `Look` (albedo, wrapped key, fill, sky, contrast, specular, rim) shaded
  procedurally on the CPU: no third-party or copied art. Clay's values reproduce the original
  generator's bytes, so the brush goldens and earlier smokes are unchanged. All five are
  uploaded at start (5 x 256 x 256 RGBA8, 1.3 MiB) with a descriptor set each; changing the
  matcap is a set bind, not an upload. Ids (`clay`, `redWax`, `porcelain`, `slate`, `cavity`)
  are what settings store; an unknown id gives Clay.
- **Filters: targets and formats.** `render::ViewportFiltersPass` owns, at the renderer's
  size: a single-sample depth image in the device's depth format (`D32_SFLOAT`, or
  `X8_D24_UNORM_PACK32`) that the multisampled depth resolves into with
  `VK_RESOLVE_MODE_SAMPLE_ZERO_BIT` (core since Vulkan 1.2, and the one depth resolve mode
  every device supports); at 1x sampling the renderer's own depth target is made `SAMPLED`
  instead of `TRANSIENT` and is read directly. The normals: an `A2B10G10R10_UNORM_PACK32`
  image (n x 0.5 + 0.5, about a tenth of a degree; drawing, blending, sampling and averaging
  resolve are required of it on every device) and, multisampled, a `TRANSIENT` image at the
  renderer's sample count that resolves into it with `VK_RESOLVE_MODE_AVERAGE_BIT` (the
  compute pass renormalises the mean). One `R16G16B16A16_SFLOAT` storage image (a required
  storage format) holds per pixel: r ambient occlusion, g the cavity factor, b view z (for the
  blur), a surface or background. If the device lacks any of these formats' features,
  `ViewportFiltersPass::normalFormat` is `UNDEFINED`, the pass's `supported()` is false, no
  normals pipelines are made and the filters stay off. Where the filters are supported, the
  renderer's multisampled colour and depth targets are not `TRANSIENT`: a filtered frame stores
  them at the end of its first scope and loads them in the second, and on a tiler (MoltenVK)
  a transient image may be memoryless.
- **Normals pipelines.** Dynamic rendering needs a pipeline's colour attachment count to match
  the scope's (`dynamicRenderingUnusedAttachments` is not core in Vulkan 1.3), so the grid,
  the matcap/flat mesh pipeline and both lit pipelines have a second variant
  (`gpu::GraphicsPipelineDesc::secondColorFormat`), with fragment shaders built again with
  `CUMADH_NORMALS` (`render/CMakeLists.txt`): they write location 1 as well. The mesh shader
  writes the normal it shades with: interpolated (turned to the viewer on a back face), or the
  facet's in Flat shading, so the filters match what is drawn; the lit shader writes the
  interpolated normal (not the bump or normal map's), turned into view space by rows added to
  its lighting uniforms; the grid writes alpha 0, and the second attachment takes the first's
  blend state (no `independentBlend`), so the grid leaves it as cleared. Filters-off frames
  bind the original pipelines and shaders, byte for byte.
- **Pass order.** With a filter on and a mesh present, `Renderer::record` opens scope A with
  two colour attachments (grid, ground plane, meshes, through the normals pipelines; colour
  and depth stored, depth resolved by sample 0, normals cleared, drawn and resolved by
  average), ends it, and runs the compute pass (8 x 8 groups). Position is rebuilt from
  reversed depth with the projection's six non-zero terms (perspective and orthographic); the
  normal is read from the normals image (edge-clamped, so border pixels have their own).
  Ambient obscurance (McGuire et al. 2011, "Alchemy"; the falloff of "Scalable Ambient
  Obscurance", 2012), in units of the radius: 16 samples on a 7-turn spiral over the
  radius's projected disk, turned and staggered per pixel by a 4 x 4 ordered pattern, each
  rounded to the pixel it falls in and rebuilt at that pixel's centre; a sample occludes by
  max(0, height above the normal's plane - 0.03 - 0.2 |v|) / (|v|^2 + 0.01), with a
  (1 - |v|^2)^3 falloff to 0 at the radius. The bias is along the normal; the 0.2 |v| term
  (about 11 degrees) absorbs the gentle folds between a coarse mesh's facets. Where the
  smooth normal leans more than about 20 to 35 degrees off the triangle seen at the pixel (a
  depth-derived plane, used only as this guard), the height is also capped at the height
  above that plane, so large flat facets under strongly bent normals (a bust's shoulders and
  base) do not occlude themselves. Cavity is the divergence of the normals: the normal
  curvature dot(n1 - n0, p1 - p0) / |p1 - p0|^2 along screen x and y, from neighbours one
  cavity scale away (0.02 of the scene radius, at least a pixel; a neighbour across a depth
  step or on the background is left out), times the scale, so it is the normal's turn across
  a fixed length of the model and does not change with zoom or screen density; past a dead
  zone of 0.08 it is eased towards 1 (1 - e^(-x / 0.25)), so crevices darken by up to the
  strength and ridges lighten by up to 0.4 of it. Scope B loads colour and depth and first
  draws the composite: a
  full-screen triangle on the far plane, depth-tested `LESS`, so it reaches exactly the samples
  a surface covers (the background, the grid and multisampled silhouette edges keep their
  background samples). It blurs both factors over 4 x 4 pixels weighted by depth difference
  and multiplies them in with a "scale" blend (`gpu::GraphicsPipelineDesc::scaleBlend`:
  destination x (source.rgb + source.a), so cavity can lighten ridges as well as darken
  crevices). Scope B then draws the wireframe, guide curves, stencil and brush cursor, which
  the filters therefore never touch, and resolves colour. The composite uses no `discard`:
  glslc turns it into demote-to-helper for Vulkan 1.3, a feature Cumadh does not enable.
- **Scene-relative settings.** Strength and radius are percentages; the radius is a fraction
  of the scene's bounding radius, so one setting suits any model size. AO is squared before
  strength is applied, so a half-open hemisphere reads as a clear shadow.
- **Coarse meshes.** The first version rebuilt normals from depth: those are the triangles'
  own, which jump at every edge, and on the 6 610-triangle Head starter both filters speckled
  along triangle edges (review, 2026-12-03). The interpolated normals are continuous, so
  neither filter sees the edges; what is left on a very coarse mesh is cavity's soft patches
  across large triangles (interpolated normals are linear across each), which the composite's
  blur softens; the guide says so.
- **Freeze overlay.** The freeze tint is drawn with the surfaces, so AO darkens frozen areas
  too. The stripes stay visible, so frozen state is still not shown by colour alone (lead
  decision, 2026-12-03).
- **Lazy images, resize and teardown.** `Renderer::prepareFilters`, called by the render
  thread before recording, makes the images the first time a frame wants a filter, at the
  current extent, and frees them (after waiting for the device) at the first frame that wants
  none; `releaseTargets` (resize, swapchain loss, shutdown) frees them too, and the next
  filtered frame makes them again at the new size. If they cannot be made (no memory), the
  failure is reported once and not retried until the next resize. With the filters off none
  of the filters' images exists, the single-scope recording and its pipelines are unchanged,
  and the frame is identical: the smoke checks that the AO-off and cavity-off frames are
  byte-equal to the plain matcap frame. The memory the filters hold while on, at 2880 x 1620
  with 4x MSAA: resolved depth 18 MiB, result 36 MiB, normals 18 MiB plus the multisampled
  normals 71 MiB (transient: memoryless where a tiler allows), 143 MiB in all (the bench's
  `allocatedByCumadh`: 181.5 MiB off, 327.8 MiB on; 99 and 164.7 MiB at 1920 x 1080).
- **Cost** (`cumadh --bench-render --bench-generate 1000000 --bench-viewport 1280x720
  --bench-filters ...`: 1920 x 1080 physical at 150 % scale, 4x MSAA, RTX 5070 Ti, debug
  build, GPU frame p50 off screen): none 0.16 ms, AO 0.26 ms, cavity 0.24 ms, both 0.26 ms
  (normals from depth before: 0.22, 0.21, 0.22); at 2880 x 1620, none 0.23 ms, AO or both
  0.46 ms, cavity 0.41 ms (before: 0.36, 0.33). Integrated GPUs are not yet measured.
- **MoltenVK.** Everything used is Vulkan 1.3 core through the RHI: dynamic rendering, sync2
  barriers, depth resolve with SAMPLE_ZERO (Metal resolves depth by sample 0 natively),
  RGBA16F storage images, a sampled depth texture and an A2B10G10R10 colour attachment with
  an averaging resolve (all supported on Apple GPUs; the format check turns the filters off
  where not), two colour attachments with one blend state (no `independentBlend`), no
  transient image that is stored or loaded, no demote-to-helper, no
  `shaderStorageImageReadWithoutFormat` (the image is `writeonly` in the compute shader and
  sampled in the composite). Not yet run on macOS.
- **Persistence.** `app::ViewSettings` (`view/shading`, `view/matcap`, `view/ambientOcclusion`,
  `view/aoStrengthPercent`, `view/aoRadiusPercent`, `view/cavity`, `view/cavityStrengthPercent`)
  in the app settings, read at start in normal runs only (smokes and tests leave them alone).
  The Viewport Filters panel (`dock.viewportFilters`, closed by default) raised the layout
  state version to 3. Its matcap library is as tall as its rows of thumbnails at the width it
  is given, so all five show without scrolling (the `--smoke-pbr --smoke-output` gallery
  checks it at 1280 x 690 and 640 x 690 logical pixels).
- **Rejected.** Normals rebuilt from depth (the first version: exact facet normals that jump
  at every triangle edge, so both filters speckled there on coarse meshes); a separate normals
  pre-pass (a second draw of every mesh on filtered frames; the second attachment of scope A
  costs only its writes, and frames without filters pay nothing, since they bind the original
  pipelines with one attachment); `dynamicRenderingUnusedAttachments` instead of pipeline
  variants (an extension, not core 1.3); HBAO or GTAO (more cost and code for a viewport aid); a
  separate blur pass (the composite's 4 x 4 gather matches the 4 x 4 pattern); `discard` in
  the composite (demote-to-helper, above). Not built: vertex-colour display (the mesh has no
  colour data), depth of field, and a status-line indicator.

### ADR-036: macOS: the viewport draws to its own Metal layer

**Status: accepted and implemented (2026-12-09), found on the first run on a real Mac (TD-035).**
Code: `src/platform/viewport_surface.h`, `viewport_surface_apple.mm`,
`viewport_surface_other.cpp`; `src/app/viewport/vulkan_viewport.cpp` (`startRendering`,
`stopRendering`, `resizeEvent`, `event`).

- **What happened.** On macOS, Qt 6.11 backs a `QSurface::VulkanSurface` window with a
  `QMetalLayer`. It takes a recursive read-write lock for writing in `setNeedsDisplayInRect:`,
  on whichever thread calls it, and the main thread's `displayLayer:` releases it after the
  display cycle. Qt's update-request delivery only tries the lock for reading and, failing,
  defers. MoltenVK 1.4.2 calls `setNeedsDisplay` on the surface's layer in every
  `vkQueuePresentKHR` (`MVKSwapchain::setLayerNeedsDisplay`, for VK_KHR_incremental_present).
  Cumadh presents on its render thread (ADR-006), so that thread took the lock and never
  released it: every update request was deferred, the main thread's redraws timed out after
  5 s ("Timed out waiting for display lock") and the viewport was never exposed. `--smoke`
  passed only when the first present came after Qt's first display (a race); the GPU tests
  timed out with no frames.
- **Decision.** On macOS `platform::ViewportSurface` adds a plain `CAMetalLayer` as a sublayer
  of the view's layer, above Qt's content layer, and makes the surface on it with
  `vkCreateMetalSurfaceEXT` (Qt's instance already enables VK_EXT_metal_surface). MoltenVK's
  `setNeedsDisplay` now reaches a layer without a lock; Qt's layer is displayed by the main
  thread only, as Qt expects, so expose events and update requests flow. The layer's frame and
  `contentsScale` are set from the window on every resize and pixel-ratio change, with implicit
  animations off, not by autoresizing (Qt's container layer notes that drifting). Windows and
  Linux keep `QVulkanInstance::surfaceForWindow`, which Qt owns.
- **Lifetime.** The viewport makes the surface with the render thread and destroys it (surface,
  then layer) only after the thread is joined; if the thread is stuck in the driver and is
  detached (ADR-006 "Bounded waits"), the surface is leaked with it. `SurfaceAboutToBeDestroyed`
  stops rendering first, so the surface goes before Qt's view.
- **Rejected.** Presenting on the main thread (undoes ADR-006's frame pacing off the UI
  thread); holding Qt's lock for reading around the present (the same thread then waits on
  its own write lock in `setNeedsDisplayInRect:` for 5 s); `QT_MAC_NO_CONTAINER_LAYER` or
  other Qt environment switches (none changes the content layer's class).
