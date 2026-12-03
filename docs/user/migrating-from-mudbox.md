# Moving your work from Mudbox to Cumadh

Cumadh cannot open Mudbox scene files (`.mud`). This page explains why, and how to bring a
Mudbox model across through files both programs read: OBJ (or FBX) for the mesh, and images
for the sculpted detail and the painted textures. It describes only what the current Cumadh can
actually do; what it cannot do yet is listed at the end.

## Why there is no `.mud` import

`.mud` import could only be built from public knowledge of the format, and that knowledge
does not exist:

- `.mud` is Mudbox's own binary scene format. Autodesk has never published a specification
  for it, and no SDK or library reads it: Autodesk's FBX SDK covers FBX, not `.mud`.
- No open-source program reads `.mud` (neither Blender nor the common mesh libraries do), so
  there is no public description to work from either.
- The only way left would be to reverse-engineer the format from files or from Mudbox
  itself, which Cumadh does not do: Cumadh aims to behave like Mudbox, not to take apart
  Autodesk's files or programs.

So `.mud` import is not feasible, and Cumadh offers the migration path below instead. If
Autodesk ever publishes the format, this decision can be revisited.

## Before you start: export from Mudbox

Open the scene in Mudbox and export, for each model you want to keep:

1. **The mesh at level 0, as OBJ**, with its UVs. Step down to the base level and export the
   selected mesh.
2. **The sculpted detail as a map.** Use Mudbox's map extraction with the level-0 mesh as the
   target and the highest level as the source, the target smoothed (Mudbox's default) and its
   UVs smoothed. Choose a **vector displacement** map in absolute tangent space (it carries
   detail that moves sideways as well as in and out), or a plain **displacement** map, and
   save it as a 32-bit floating-point EXR. Set the sculpt layers' visibility and strength the
   way you want them first: the map holds the shape you see, with the visible layers in it.
   The UVs must not overlap, or two parts of the model would share one area of the map.
3. **Optionally, the mesh at its highest subdivision level, as OBJ**, for ways 2 and 3 below
   (or as a reference to compare with). The same rule holds: Cumadh receives the shape you see.
4. **The painted textures, as images.** Export each paint channel (or each paint layer you
   want to keep) as EXR, TIFF or PNG. Cumadh reads those three (and JPEG); it does not read PSD,
   so choose one of them rather than a Photoshop file.

FBX works for the mesh too: Cumadh reads an FBX file's geometry, so use it if that is easier.
Mudbox's menu names differ between versions; its own help describes exporting meshes and
paint layers.

## Bringing the model into Cumadh

Way 1 keeps the most: Mudbox's base mesh, its UVs and textures, and subdivision levels with
the detail on a sculpt layer. Ways 2 and 3 need only the highest-level OBJ.

### Way 1: keep the base mesh, the UVs and the levels (detail from the map)

1. **File > Import** the level-0 OBJ. It becomes the model's base mesh, with Mudbox's UVs.
2. **Mesh > Add New Subdivision Level** (Shift+D) until the model has as many levels as the
   one the map was extracted from (the level indicator shows "level 4 of 0-4", for example).
3. **Mesh > Import Displacement Map as Layer…** and fill in the dialog:
   - **Map file**: the EXR you exported. If it is one tile of a UDIM set (`name.1001.exr`,
     `name.1002.exr`, …), choosing any tile brings the whole set.
   - **Type**: *Vector displacement, absolute tangent* for a vector displacement map, or
     *Displacement (along the normal)* for a plain one. Choosing the file sets it from the
     file: a one-channel (grey) map is a plain displacement, a colour map a vector one.
   - **Midpoint** 0 and **Scale** 1 for a 32-bit floating-point map. An 8 or 16-bit map
     usually puts "no displacement" at mid-grey: use midpoint 0.5 and, as the scale, the
     height the map's full range stands for.
   - **Map made on level** 0, and **Apply to level** the highest level.
   - **Layer name**: the file's name unless you type another.

   **Import** adds a new sculpt layer that holds the detail, on top of the level's layers,
   and makes it the current layer. Fade, mute or sculpt on it like any layer; **Edit > Undo**
   takes it away again. The status bar says if parts of the model found no map (their UVs lie
   on a UDIM tile the map does not have). If the map cannot be used, the dialog comes back
   with the reason under its fields and your settings kept.
4. Load the textures into the **Material** panel's channels as in way 2, step 2: the UVs are
   Mudbox's, so they fit.

What to know: the detail arrives as one layer, with Mudbox's visible layers in it. Both
programs smooth the base with Catmull-Clark subdivision before adding the map; where their
rules differ (open borders, corners of UV islands), the detail can sit slightly differently
than in Mudbox. Cumadh's own maps (**Mesh > Extract Texture Maps…**) import back onto the same
model exactly, and the dialog picks the type from their file names; maps written by Mudbox
have not yet been checked against Mudbox itself.

### Way 2: keep the UVs and textures (no levels below the detail)

1. **File > Import** the highest-level OBJ. It becomes the model's base mesh, with every
   detail of the sculpt and the UVs Mudbox gave that level.
2. In the **Material** panel, choose each channel (Diffuse, Specular and so on) and
   **Load Texture…** the image you exported for it. UDIM tile sets load as one texture.
3. Sculpt on, paint new paint layers, or add subdivision levels above it
   (**Mesh > Add New Subdivision Level**).

What you lose: the levels below the one you exported (Cumadh cannot work out a coarser mesh
from a finer one), and the separate sculpt layers (they arrive flattened). A dense mesh with
no lower levels is slower to sculpt broad changes on.

### Way 3: get subdivision levels back (new topology)

1. **File > Import** the highest-level OBJ, as above.
2. **Mesh > Remesh…** it to a clean quad base (for example as many quads as your Mudbox
   level 0 had), with **Levels to rebuild** on Automatic: Cumadh builds a new base mesh and
   subdivision levels on it that carry the imported detail.
3. Make new UVs with **Mesh > UV > Auto UV…** if you will paint.

What you lose: Mudbox's base topology and its UVs, so the textures exported from Mudbox no
longer fit the model (Cumadh cannot yet transfer a texture from one set of UVs to another), and
the separate sculpt layers.

### Save

Save the result as a Cumadh project (**File > Save Project**, `.cumadh`). From then on, work in
Cumadh's own format, which keeps levels, sculpt layers, paint layers and materials.

## Finding your way around

Cumadh's window follows Mudbox's, with a few differences:

| In Mudbox, or what you want | In Cumadh |
|---|---|
| Tool trays | The **tool tray** along the bottom: Sculpt Tools, Paint Tools, Stamps, Stencils, Brush Presets and Material, as tabs. `Tab` in the viewport switches between Sculpt Tools and Paint Tools, as in Mudbox |
| Properties window | The **Properties** panel, top right: every setting of the current brush, in sections (Brush, Stamp, Stencil, Falloff, Stroke, Mirror) |
| Layers, Object List | The **Layers**, **Paint Layers** and **Objects** tabs, bottom right |
| Window > Layouts | **Windows > Layout**: Sculpting, Painting and Custom (**Save Layout as Custom**); **Reset Layout** puts every panel back |
| Quick brush settings, finding a command | **Shift+Space** (quick brush settings at the pointer) and **F3** (**Find Command**, which finds every command, brush, stamp, stencil, preset and panel) |
| What is the brush set to? | The **status bar**: the tool line names the brush, stamp, stencil and mirror in use, and the level text shows the subdivision level |

## What Cumadh cannot import yet

These gaps make the migration lossier than it needs to be; each is on the list for a later version:

- a mesh file as a **subdivision level** of the model already open (Mudbox's level 0 and its
  higher levels as one multires model): Cumadh numbers a level's vertices the way OpenSubdiv
  subdivides, which need not match the vertex order of a mesh Mudbox subdivided;
- a mesh file as a **sculpt layer** (so Mudbox's layers could come across one by one);
- an image as a **paint layer**, rather than as a material channel's texture, and PSD files;
- transferring textures from one set of UVs to another after a remesh.
