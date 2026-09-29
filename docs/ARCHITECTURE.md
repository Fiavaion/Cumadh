# ARCHITECTURE.md — Cré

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
that link neither Qt nor Vulkan; a `cre_headless` test executable proves it.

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
mesh's positions, the implicit base layer's offsets are `detail`, staleness is tracked
per level until the BVH slice adds per-node flags, and `SceneObject::mesh` is a
`MultiresMesh` (`core/multires/multires_mesh.h`).

### 2.3 `Freeze` (mask)
Per-level `std::vector<float>` in [0,1]; brushes multiply weight by `1 − freeze`.

### 2.4 `Scene`
Objects (each a `MultiresMesh` + materials + paint layers), cameras, lights, bookmarks,
stamps/stencils libraries, brush presets. Serialises to `.cre`.

### 2.5 Undo
Command pattern with **delta records**: a stroke stores (level, node id, vertex ids,
old offsets) for touched nodes only. Memory-capped ring; oldest entries coalesced.
Topology-changing ops (subdivide, remesh) store full snapshots.
As built (ADR-009, `core/undo/`): no BVH node ids yet (a stroke delta lists its vertices
and the caller maps them to nodes); level operations keep what they remove instead of a
copy of the whole mesh.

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

## 5. Falloff curves

`FalloffCurve { std::array<vec2, 8> pts; uint8_t n; }` → Catmull-Rom → `LUT256`.
Presets: Mudbox defaults (see `MUDBOX_PARITY.md` §4). The curve editor widget in
`app/` edits the same struct used by sculpt and paint.

## 6. Rendering

- **RHI (`gpu/`):** Vulkan 1.3, dynamic rendering, timeline semaphores, one graphics
  queue + one transfer queue. Buffers: per-BVH-node vertex ranges so partial
  `vkCmdCopyBuffer` updates touch only dirty nodes. Descriptor indexing for materials.
- **Renderer (`render/`):** passes: opaque (matcap | PBR), wireframe overlay, freeze
  overlay, stencil overlay (screen-space quad), grid, gizmos, id-buffer for picking.
  SSAO optional pass.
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

## 8. Project format (`.cre`)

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
| ADR-009 | 2026-09-29 | Undo stores stroke deltas as the touched vertices' offsets (finals only on the base) with finals kept derived from offsets; level operations keep what they remove; stepping levels is not undoable; memory cap merges or drops the oldest entries |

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
presentation are now Cré's own, on the render thread.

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
  All of it is exercised by `cre --smoke-render-thread`.

### ADR-007: import yields a scene of objects

**Status: accepted and implemented (2026-09-28, user decision: FBX imports as separate
objects by default, with an option to combine them).** Until then every reader returned
one `Mesh` and FBX merged all its mesh nodes into it.

- Data model: `core/scene/scene.h` holds the M1 subset of §2.4: `Scene` is a list of
  `SceneObject { name, Mesh mesh, visible }`, Qt- and Vulkan-free. Multires levels,
  materials, layers, lock and groups are added to `SceneObject` by the milestones that
  need them; the list itself is what later work (selection, undo, `.cre`) builds on,
  which is why this is recorded here.
- Import: `io::importScene(path, ImportOptions)` returns a `SceneReadResult`. FBX gives
  one object per mesh node in depth-first hierarchy order, named after the node and made
  unique with `_02`, `_03` … `_99`, `_100` (two-digit zero-padded below 100, user decision
  2026-09-29; `NameAllocator`: a hash set of taken names and the next suffix
  per base, O(1) per name however many nodes share one; 10 000 in about 0.2 s in debug,
  where scanning the objects per suffix took 66 s for 4 000); OBJ, PLY and STL give one
  object named after the file (OBJ `o`/`g` groups are not split).
  `ImportOptions::combineObjects` merges them with `cre::combineObjects` (per-corner UVs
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
- **Not yet:** per-BVH-node rebuilds and partial uploads (the BVH slice), creases,
  "Recompute subdivision" (MUDBOX_PARITY §7), undo snapshots of level operations (the
  undo slice; deleting a level asks first until then), levels in `.cre` (M6).

### ADR-009: what undo stores, and why it is bit-exact

**Status: accepted and implemented (2026-09-29, M2 undo slice).** PRD M2 requires "Undo
of 200 strokes restores mesh bit-exactly" with a level-aware, memory-capped history
(§2.5). Code: `core/undo/` (in `cre_core`, Qt- and Vulkan-free), tests
`tests/core/undo/`.

- **Stroke deltas store offsets.** Per vertex a stroke touched on its level:
  the vertex id and its stored value before and after, which is the final position
  on the base and the tangent-frame `detail` above it (ADR-008). Positions are not enough
  above the base: a level re-derives its finals from `detail` whenever a lower edit
  re-smooths it, and `toLocal(final − smoothed)` does not give back the offset's bits.
  28 bytes per touched vertex. The recorder (`StrokeRecorder`) keeps each vertex's value
  the first time a dab of the stroke reaches it (a bitmap over the level, cleared word by
  word afterwards), sorts by vertex id, and returns a `StrokeDelta` for `UndoStack::push`.
- **Canonical finals.** `setPositions` stores the brush's position as the final, which
  differs by rounding from `smoothed + frame.toWorld(detail)`, what a re-smoothing of the
  level computes. `StrokeRecorder::endStroke` rewrites the touched finals with that
  expression (`MultiresUndoAccess::canonicalFinal`, the same one `rebuildLevel` uses).
  With this invariant a level above the base is a pure function of its offsets and the
  level below, so a re-smoothing never loses anything and undo can restore offsets
  alone. Rejected: storing finals and offsets (twice the memory, and a level re-smoothed
  between the stroke and its undo still would not match); a whole-level snapshot per
  re-smoothing (far too large).
- **Undo writes stored state directly** through `MultiresUndoAccess`, a friend of
  `MultiresMesh` (the only change to `multires/`): offsets with their finals recomputed,
  levels moved out and back, and the staleness mark. Levels above an undone stroke are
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
  Default 1 GiB; `undoBudgetForRam` gives a fraction of RAM that the platform layer
  reports. After each record, and when the budget is lowered, the oldest applied history
  shrinks until it fits or one entry is left: the two oldest entries merge if they are
  strokes on the same mesh and level whose merge is no larger than the newer one (that
  frees at least what dropping the oldest would, and keeps the oldest state reachable);
  otherwise the oldest entry is dropped. A redo branch is never trimmed. Trimming the
  saved state leaves no state clean.
- **Tests and mutations.** The 200-stroke test (random strokes on random levels with
  level steps, adds and deletes between them, undone and redone as a whole) and the
  level-operation round trips fail under each of: storing finals instead of offsets,
  re-recording a vertex's value on a later dab, skipping canonical finals, not marking
  levels above an undone stroke stale, not restoring the base's offsets after deleting
  lower levels; the stack's tests fail under wrong accounting and merge or drop policy.
- **Not yet:** BVH node ids in deltas and the StrokeWorker / app wiring (their slices);
  undo does re-smoothing on the calling thread when it shows a stale level; sculpt
  layers (M3) will need a delta per layer.
