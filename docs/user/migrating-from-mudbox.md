# Moving your work from Mudbox to Cré

Cré cannot open Mudbox scene files (`.mud`). This page explains why, and how to bring a
Mudbox model across through files both programs read: OBJ (or FBX) for the mesh, and images
for painted textures. It describes only what the current Cré can actually do; what it cannot
do yet is listed at the end.

## Why there is no `.mud` import

PRD M6 asked for `.mud` import as a "should", on condition that it be built from public
knowledge of the format only. That knowledge does not exist:

- `.mud` is Mudbox's own binary scene format. Autodesk has never published a specification
  for it, and no SDK or library reads it: Autodesk's FBX SDK covers FBX, not `.mud`.
- No open-source program reads `.mud` (Blender and the common mesh libraries Cré surveyed,
  RESEARCH §2 and §5, do not), so there is no public description to work from either.
- The only way left would be to reverse-engineer the format from files or from Mudbox
  itself, which Cré's rules exclude (CLAUDE.md, "Things to avoid": behavioural parity is
  the goal; reverse-engineering binaries is not).

So `.mud` import is not feasible, and Cré offers the migration path below instead
(ARCHITECTURE ADR-029). If Autodesk ever publishes the format, this decision can be
revisited.

## Before you start: export from Mudbox

Open the scene in Mudbox and export, for each model you want to keep:

1. **The mesh at its highest subdivision level, as OBJ.** Step up to the finest level and
   export the selected mesh. Set the sculpt layers' visibility and strength the way you want
   them first: Cré receives the shape you see, with the layers flattened into it.
2. **Optionally, the mesh at level 0, as OBJ**, if you mean to rebuild the detail by hand.
3. **The painted textures, as images.** Export each paint channel (or each paint layer you
   want to keep) as EXR, TIFF or PNG. Cré reads those three (and JPEG); it does not read PSD,
   so choose one of them rather than a Photoshop file.

FBX works for the mesh too: Cré reads an FBX file's geometry, so use it if that is easier.
Mudbox's menu names differ between versions; its own help describes exporting meshes and
paint layers.

## Bringing the model into Cré

Pick one of two ways, depending on what matters more to you: keeping your UVs and painted
textures, or getting subdivision levels back.

### Way 1: keep the UVs and textures (no levels below the detail)

1. **File > Import** the highest-level OBJ. It becomes the model's base mesh, with every
   detail of the sculpt and the UVs Mudbox gave that level.
2. In the **Material** panel, choose each channel (Diffuse, Specular and so on) and
   **Load Texture…** the image you exported for it. UDIM tile sets load as one texture.
3. Sculpt on, paint new paint layers, or add subdivision levels above it
   (**Mesh > Add New Subdivision Level**).

What you lose: the levels below the one you exported (Cré cannot work out a coarser mesh
from a finer one), and the separate sculpt layers (they arrive flattened). A dense mesh with
no lower levels is slower to sculpt broad changes on.

### Way 2: get subdivision levels back (new topology)

1. **File > Import** the highest-level OBJ, as above.
2. **Mesh > Remesh…** it to a clean quad base (for example as many quads as your Mudbox
   level 0 had), with **Levels to rebuild** on Automatic: Cré builds a new base mesh and
   subdivision levels on it that carry the imported detail.
3. Make new UVs with **Mesh > UV > Auto UV…** if you will paint.

What you lose: Mudbox's base topology and its UVs, so the textures exported from Mudbox no
longer fit the model (Cré cannot yet transfer a texture from one set of UVs to another), and
the separate sculpt layers.

### Save

Save the result as a Cré project (**File > Save Project**, `.cre`). From then on, work in
Cré's own format, which keeps levels, sculpt layers, paint layers and materials.

## What Cré cannot import yet

These gaps make the migration lossier than it needs to be; each is logged as technical debt
(TECHNICAL_DEBT.md TD-039):

- a mesh file as a **subdivision level** of the model already open (Mudbox's level 0 and its
  higher levels as one multires model): Cré numbers a level's vertices the way OpenSubdiv
  subdivides, which need not match the vertex order of a mesh Mudbox subdivided;
- a mesh file or a **displacement / vector displacement map as a sculpt layer** (so Mudbox's
  layers could come across one by one, or detail could arrive as a map on level 0);
- an image as a **paint layer**, rather than as a material channel's texture, and PSD files;
- transferring textures from one set of UVs to another after a remesh.
