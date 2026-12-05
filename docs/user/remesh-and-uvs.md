# Remeshing and UVs

[Back to the guide](index.md)

Mudbox has no remesher or automatic UV tool; these are Cumadh's own.

**Early beta.** Remesh, Guide Curves and Auto UV are early beta features, marked **(Beta)**
in the Mesh menu. They work, but some models come out with rough spots: thin parts such as
an ear lobe or the bone of a skull, and folds where the surface turns sharply. Check the result
before you carry on, and use **Edit > Undo** if it is not right.

## Remesh

**Mesh > Remesh…** rebuilds the model as a clean, all-quad base mesh, then rebuilds its
subdivision levels so they keep the detail you sculpted. Use it on scans, triangle meshes or
models whose faces have become stretched.

- **Model** and **Source level**: the surface to remesh (the highest level by default).
- **Target quads**: about how many quads the new base has (20,000 by default).
- **Adaptive density** (on by default): smaller quads where the surface curves more or is thin
  (an ear's rim, the lips, a finger, a nostril's wall, the gap of a closed mouth), larger
  where it is flat and broad. The total still follows **Target quads**; no quad is more than
  about 8 times smaller in area than the average. Turn it off for quads of one size
  everywhere.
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
  puts more quads along them, easing off over about two quads to either side.

Guide curves steer the flow of the quads near them: within about half a quad of a curve the
edges line up with it, and the pull fades out over two quads, so the rest of the model keeps
the flow it would have had without curves. They are not a hard border the quads must stop at,
and an edge loop does not land exactly on the curve. The remesher smooths a shaky curve first,
and where two curves cross at a sharp angle the shorter one gives way around the crossing.

## Auto UV

**Mesh > UV > Auto UV…** makes new UVs for the current model, with seams where they show
least, packed into UDIM tiles. The model's old UVs are replaced; **Edit > Undo** brings them
back.

- **Method**: **Few seams** (the default) opens each piece of the model as one piece of UVs,
  cut along a few short seams; a head gets one piece with its seams round the back. Parts that
  would stretch too much as one piece, such as legs, arms and fingers, get more pieces
  automatically, and the status bar says so. **Charts** cuts the model into more, smaller
  pieces with less stretch.
- **Keep seams off the front** (Few seams, on by default): seams avoid the side the Front view
  looks at, which is a model's face when it faces the front.
- **Texture size** and **Margin**: the texture the UVs are laid out for, and the space between
  pieces.
- **UDIM tiles**: how many tiles to spread the pieces over.
- **Symmetry**: lay out mirrored halves the same way.
- **Protect / attract strength**: how strongly the painted controls below are followed.
- **Density strength**: how many times the texels per unit length a painted Density area gets
  (2 by default: twice as sharp).

With **Symmetry** on, Few seams lays out one half, so a seam runs down the middle of the model.
Turn Symmetry off for a face with no seam on it. A model Few seams opens as one piece fills one
UDIM tile, however many you ask for; use Charts to spread it over more.

### Painted controls

You can steer the seams by painting with the Freeze brush and storing what you painted:

- **Mesh > UV > Protect > Set from Freeze**: seams must not run through the frozen area (a
  face, for example).
- **Mesh > UV > Attract > Set from Freeze**: seams should run through it (behind the ears, for
  example).
- **Mesh > UV > Seams > Set from Freeze**: seams that must be cut, one path per stroke.
- **Mesh > UV > Density > Set from Freeze**: the frozen area gets more texels (a face, for
  example), so the rest, such as the back of the head, gets fewer.

**Show as Freeze** turns a stored control back into frozen areas so you can see and repaint
it; **Clear** removes it. The Auto UV dialog lists which controls it will use. If the model
already has paint, Cumadh asks before replacing its UVs.

The **UV Layout** panel shows the result over the UDIM tiles.

## Lighter exports (decimation)

To send a lighter copy of a model to another program, use **File > Export…** and tick
**Decimate to … % of the triangles**. Cumadh writes a reduced copy and leaves your scene as it
is; borders and UV seams are kept. See [Saving, exporting and recovery](saving-and-exporting.md).

Next: [Saving, exporting and recovery](saving-and-exporting.md)
