# Saving, exporting and recovery

[Back to the guide](index.md)

## Projects

A Cré project (`.cre`) keeps everything: every model with all its levels, sculpt layers,
frozen areas, guide curves, UVs and paint layers, plus the materials, lights, camera and
bookmarks.

| Command | Key |
|---|---|
| File > New Project | `Ctrl+N` |
| File > Open Project… | `Ctrl+O` |
| File > Open Recent | (the last ten projects) |
| File > Save Project | `Ctrl+S` |
| File > Save Project As… | `Ctrl+Shift+S` |

The window title shows the project's name, with `*` when there are changes you have not
saved. Before New, Open, Import or closing Cré, you are asked whether to save them
(**Save**, **Don't Save** or **Cancel**).

Saving and opening large projects shows a progress window. Keep projects in your own folders
(your documents or your network drive in a lab), not in Cré's install folder.

## Exporting

**File > Export…** (`Ctrl+E`) writes your models for other programs:

- **Format**: OBJ with an MTL material library, or FBX 7.4 binary.
- **Level**: each model's shown level, or one level you choose.
- **Sculpt layers**: flattened as shown, or also one mesh file per layer.
- **Paint layers**: flattened per channel, or also every layer's images.
- **Copy the materials' textures beside the file** and **Leave hidden models out**.
- **Decimate to … % of the triangles**: a lighter copy for games or previews; your scene does
  not change.

To bake detail into texture maps instead, see [Extracting maps](map-extraction.md). To move
work from Mudbox, see [Moving your work from Mudbox](migrating-from-mudbox.md).

## Autosave and crash recovery

Cré saves a recovery copy of your work in the background every few minutes (every 5 minutes
unless you change it in **Edit > Preferences > General**).

If Cré closes unexpectedly, the next time you start it a message offers the recovery copy:

- **Recover** opens it, so you lose at most the last few minutes. Save it as a project
  straight away.
- **Discard** deletes the copy.
- **Later** leaves the copy alone for now.

The message does not block the window: you can look at what is open before you choose.

Autosave is a safety net, not a replacement for saving: press `Ctrl+S` often.

Next: [Preferences](preferences.md)
