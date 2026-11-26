# Remeshing and UVs

[Back to the guide](index.md)

Mudbox has no remesher or automatic UV tool; these are Cumadh's own.

## Remesh

**Mesh > Remesh…** rebuilds the model as a clean, all-quad base mesh, then rebuilds its
subdivision levels so they keep the detail you sculpted. Use it on scans, triangle meshes or
models whose faces have become stretched.

- **Model** and **Source level**: the surface to remesh (the highest level by default).
- **Target quads**: about how many quads the new base has (20,000 by default).
- **Adaptive density**: smaller quads where the surface curves more, larger where it is flat.
- **Preserve sharp edges**: creases sharper than 60 degrees become edge loops.
- **Symmetry**: remesh one half and mirror it, so the new mesh is symmetrical.
- **Keep the frozen region as a boundary**: the edge of the frozen area becomes an edge loop.
  Freeze an area first ([Sculpting](sculpting.md)) to use it.
- **Follow the guide curves** and **Density along curves**: see below.
- **Levels to rebuild**: how many subdivision levels the new base gets (Automatic by default).

Click **Remesh**. It runs in the background. The new mesh replaces the old one; **Edit >
Undo** brings the old one back. Paint is removed, because the new mesh has no UVs yet: run
Auto UV (below) before painting again.

### Guide curves

Guide curves tell the remesher where edge loops should run, for example around the eyes and
mouth.

- Turn on **Mesh > Guide Curves > Draw Guide Curves** and drag on the model to draw curves.
  Hold **Ctrl** and drag to erase curves under the brush.
- **Show Guide Curves** shows or hides them; **Clear Guide Curves** removes them all.
- In the Remesh dialog, **Follow the guide curves** uses them, and **Density along curves**
  puts more quads along them.

## Auto UV

**Mesh > UV > Auto UV…** makes new UVs for the current model, with seams where they show
least, packed into UDIM tiles. The model's old UVs are replaced; **Edit > Undo** brings them
back.

- **Texture size** and **Margin**: the texture the UVs are laid out for, and the space between
  pieces.
- **UDIM tiles**: how many tiles to spread the pieces over.
- **Symmetry**: lay out mirrored halves the same way.
- **Protect / attract strength**: how strongly the painted controls below are followed.

### Painted controls

You can steer the seams by painting with the Freeze brush and storing what you painted:

- **Mesh > UV > Protect > Set from Freeze**: seams must not run through the frozen area (a
  face, for example).
- **Mesh > UV > Attract > Set from Freeze**: seams should run through it (behind the ears, for
  example).
- **Mesh > UV > Seams > Set from Freeze**: seams that must be cut, one path per stroke.

**Show as Freeze** turns a stored control back into frozen areas so you can see and repaint
it; **Clear** removes it. The Auto UV dialog lists which controls it will use. If the model
already has paint, Cumadh asks before replacing its UVs.

The **UV Layout** panel shows the result over the UDIM tiles.

## Lighter exports (decimation)

To send a lighter copy of a model to another program, use **File > Export…** and tick
**Decimate to … % of the triangles**. Cumadh writes a reduced copy and leaves your scene as it
is; borders and UV seams are kept. See [Saving, exporting and recovery](saving-and-exporting.md).

Next: [Saving, exporting and recovery](saving-and-exporting.md)
