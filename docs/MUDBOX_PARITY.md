# MUDBOX_PARITY.md — Behavioural specification

What "Mudbox parity" means, feature by feature, written from the public user manual
and hands-on use of the final Mudbox release. Each item is **must** (MVP) or
**should** (MVP if time allows, else M7+). Code that implements an item cites its
section number in a comment.

Where Mudbox exposes a numeric default, reproduce it. Where behaviour is subtle,
capture it in a checklist item that a tester can verify side by side with Mudbox.

---

## 1. Application shell — must

- Single-window, dockable panels: Viewport (centre), tool trays (bottom: Sculpt Tools,
  Paint Tools, Pose Tools, Select/Move Tools), Properties (right), Layers, Object List,
  Viewport Filters, Camera Bookmarks, Stamps, Stencils, Falloff, Material Presets,
  Lighting Presets, Image Browser, Object List.
- Layout presets: Sculpting, Painting, Custom; saveable.
- Heads-up viewport text: object name, level, poly count, FPS (toggle).
- Menus: File, Edit, Create, Mesh, Curves, Display, Windows, Help.
- Preferences dialog with tabs mirroring Mudbox: General, Interface, Viewport, Hotkeys,
  Sculpt, Paint, Tablet, Bookmarks.

## 2. Navigation — must

Maya scheme is the default (PRD D8). Tester checklist:

- [ ] `Alt+LMB` drag tumbles about the **focus point** (last framed / clicked); tumble
      speed matches Mudbox at default sensitivity.
- [ ] `Alt+MMB` drag tracks (pans) in screen plane.
- [ ] `Alt+RMB` drag dollies; horizontal motion in, vertical out, as Mudbox.
- [ ] Scroll wheel dollies toward cursor position (preference: toward centre).
- [ ] `F` frames selected object (or selected faces); `A` frames all.
- [ ] `Alt+MMB` click (no drag) sets the tumble pivot to the surface under cursor when
      "Tumble on object" preference is on.
- [ ] Orthographic presets: numpad / `View` menu; `Space` toggles perspective/ortho.
- [ ] Camera bookmarks: `Ctrl+1..9` store, `1..9` recall; bookmarks panel lists them.
- [ ] Field of view and clipping editable in camera properties.
- [ ] Navigation continues to work while a stroke is *not* in progress; `Alt` pressed
      mid-stroke ends the stroke (Mudbox behaviour).
- [ ] Presets: "ZBrush" (RMB/`Alt`-free scheme) and "Blender" (MMB) selectable in
      Preferences → Interface; hotkey table updates accordingly.

## 3. Sculpt tools — must unless marked

Common properties: Size, Strength, Mirror (Off/X/Y/Z/Local/Tangent/Topological),
Steady Stroke (on/off, distance), Build Up, Use Stamp, Stamp Spacing, Randomize,
Invert (`Ctrl` while sculpting), Smooth on `Shift`, Falloff curve, Remember Size,
Strength on Pressure, Size on Pressure, Direction (Normal/Screen/X/Y/Z/Average Normal).

| Tool | Behaviour to match | Notes |
|---|---|---|
| Sculpt | Raises surface along direction; `Ctrl` inverts | Default Size 15, Strength 25 |
| Smooth | Laplacian-style relax weighted by falloff; preserves volume moderately | Also on `Shift` |
| Grab | Latches vertices on press, moves them with cursor in screen plane or along normal | must latch — no re-gather during drag |
| Pinch | Pulls vertices toward stroke centre line | |
| Flatten | Projects vertices onto plane defined by average normal at first dab (option: per-dab) | "Plane locked at start" option |
| Foamy | Soft, inflated build-up along normals | |
| Spray | Randomised dabs within radius | |
| Repeat | Re-applies stamp at spacing | |
| Imprint | Single stamped impression on click | |
| Wax | Builds up clay-like with a soft cap; blends into existing surface | Signature Mudbox feel — golden test |
| Scrape | Cuts down to a plane below the surface | |
| Fill | Raises up to a plane above the surface | |
| Knife | Sharp crease along stroke | |
| Smear | Latches and drags surface tangentially | latches |
| Bulge | Inflates along vertex normals | |
| Amplify | Exaggerates existing detail (difference from smoothed) | |
| Contrast | Increases delta between high and low | |
| Freeze | Paints mask; `Ctrl` erases; `Ctrl+Shift` invert | see §7 |
| Erase | Removes layer displacement toward zero on active layer | |
| Sculpt-along-curve / Curve tools | **should** | M7 |
| Pose tools (soft-select move/rotate/scale) | **should** | M7 |

Size is in screen pixels by default with an option for world units; Strength 0–100.
`Ctrl+Shift` in most tools inverts and smooths (verify per tool).

## 4. Falloff curves — must

- Falloff panel shows 12 preset curves (linear, smooth, sharp, hard-edged, ring, etc.).
  Reproduce the shapes; names may differ.
- Curve editor: drag points, add on click, delete with `Delete`, reset. Up to 8 points.
- The curve maps normalised distance (0 centre → 1 edge) to weight (0–1); evaluated
  as a smooth spline through points (Catmull-Rom is acceptable; verify shape against
  Mudbox presets visually).
- Falloff applies identically to sculpt and paint tools.
- Per-brush falloff is stored in the brush preset.

## 5. Stamps and stencils — must

**Stamps** (alpha applied per dab):
- Library panel of image alphas (PNG/TIFF/EXR greyscale); user folders.
- Properties: Rotate (fixed / follow stroke / random), Scale, Spacing, Randomize
  rotation/scale/strength, Invert, Fade.
- Stamp is sampled in tangent space aligned to stroke direction when "Follow stroke".

**Stencils** (screen-projected):
- Library panel; one active stencil at a time.
- Show/hide `Q`; move `S+LMB`, rotate `S+MMB`, scale `S+RMB` (defaults match Mudbox).
- Opacity slider; Invert; Tile; Lock to camera option.
- Stencil modulates any sculpt or paint tool by its greyscale at the projected point.

## 6. Map extraction — must

Dialog "Extract Texture Maps" with map types, each addable in one job:
- Normal Map (tangent / object space), Displacement Map, **Vector Displacement Map**,
  Ambient Occlusion, Cavity, Curvature (should).
- Source: mesh + level (high); Target: same mesh at lower level **or** a different
  object (target mesh with UVs).
- Options: search distance (best guess + manual), smooth target UVs (yes/no),
  antialiasing (1×/2×/4×), image size (512–8192, UDIM per tile), bit depth (8/16/32),
  format (EXR/TIFF/PNG), edge padding, flip Y/normal channels toggles.
- **Vector displacement spaces:** Absolute Tangent (default), Tangent (relative),
  Object, World. Output is 32-bit float EXR by default.
- Vector displacement round-trip: Mudbox's "Displacement Map → Sculpt Layer" import
  applies a scalar/vector map back to a level as a new layer — **must**.
- Preview: "Apply to material" toggle after extraction.

Validation assets (`tests/assets/vdm/`): a low-res head with UVs, high-res sculpt,
reference VDM exported from Mudbox is **not** to be committed (proprietary output);
instead references are generated by Blender's Cycles bake and validated visually in
Maya/Arnold. Tolerance in PRD M4.

## 7. Layers, freeze, levels — must

**Levels:** `Shift+D` add level, `Page Up/Down` step, "Delete highest level",
"Recompute subdivision", memory warning above estimate.
**Sculpt layers:** panel with per-level tabs; New, Duplicate, Delete, Merge Down,
Merge Visible, Flatten; opacity −100..100 (negative inverts); mute/solo; lock;
rename; reorder by drag; "Bake to base" (collapse to level 0 — should).
**Paint layers:** same panel, per channel; blend modes: Normal, Multiply, Screen,
Overlay, Add, Subtract, Darken, Lighten, Hard Light, Soft Light, Difference.
**Freeze:** paintable mask; `Ctrl+F` freeze from selection (should), invert, clear,
freeze border of level, freeze by curvature (should); frozen shown as blue overlay
with adjustable opacity.

## 8. Hotkeys — must (defaults; all remappable)

| Key | Action |
|---|---|
| `B` / `M` | Size / Strength drag-adjust (or `Ctrl+MMB` drag size, `Ctrl+RMB` strength) |
| `Shift` | Smooth while held |
| `Ctrl` | Invert while held |
| `Alt` | Navigation modifier |
| `F` / `A` | Frame selected / all |
| `W` | Wireframe toggle |
| `Q` | Stencil visibility |
| `S`+mouse | Stencil transform |
| `X` / `Y` / `Z` | Mirror axis toggles (should) |
| `Page Up/Down` | Level up/down |
| `Shift+D` | Add subdivision level |
| `Ctrl+Z` / `Ctrl+Y` | Undo / Redo |
| `1–9`, `Ctrl+1–9` | Camera bookmarks |
| `Space` | Perspective/ortho toggle |
| `Tab` | Cycle sculpt/paint tool trays (should) |
| `Delete` | Delete layer/object |
| `Ctrl+S`, `Ctrl+O`, `Ctrl+N` | Save/Open/New |

## 9. Painting — must unless marked

- Channels: Diffuse, Specular, Gloss, Bump, Normal, Reflection, Emissive, Opacity
  (should), Incandescence (should).
- Tools: Paint Brush, Projection (image stamp with screen-space projection), Airbrush,
  Pencil, Paint Erase, Clone, Dry Brush, Dodge, Burn, Contrast, Hue, Saturation, Blur.
- Colour picker, colour swatches, opacity, flow; texture size on layer creation
  (512–8192); UDIM tiles; Ptex (should).
- Layer stack per channel; export flattened or per layer; PSD export (should).
- Image Browser panel for stamps/stencils/projection sources.

## 10. Viewport display and filters — must

- Shading: Matcap (with library), Lit (PBR), Flat, Wireframe overlay per level,
  Vertex colours.
- Viewport filters: Ambient Occlusion (SSAO), Depth of Field (should), Tone Mapping,
  Cavity (should), Normal Map preview, Displacement preview off/on.
- Lighting: 3-point default, IBL from EXR, light presets panel.
- Display options: grid, ground plane, gradient background, silhouette outline (should).

## 11. Object and scene — must

- Object List: multiple meshes, visibility, lock, group; select by click / marquee.
- Create menu: sphere, cube, plane, cylinder, basic head/body base meshes (ship
  original assets, not Autodesk's).
- Transform tools: move/rotate/scale gizmo for whole objects.
- Selection: object, faces (marquee + paint select), "Hide selected/unselected"
  (`Ctrl+H` / `Shift+H`, show all `Alt+H`) — hidden faces not sculpted.
- Mesh menu: Add level, Delete level, Recompute, Flatten to base, Mirror mesh,
  Center pivot, Freeze transforms, Export selection.

## 12. Import / export — must

- Import: OBJ, FBX, PLY, STL; options: units, merge UV borders, keep quads.
- Export: OBJ (per level), FBX (with materials + map references), PLY, STL,
  layer stack flattened/per layer, maps per §6.
- Mudbox `.mud` import: **should**, from public knowledge only (PRD M6).

## 13. Explicitly deferred to M7+ (documented so they are not lost)

Pose tools, curve-based sculpting, vector-displacement stamps (Mudbox 2014+ VDM
stamps — **strong candidate for M7**), PTEX as default, Quick UV mapping dialog
(superseded by xatlas auto-UV), "Send to Maya" (replace with USD/Blender bridge),
Photoshop live link, Mudbox render-to-image.
