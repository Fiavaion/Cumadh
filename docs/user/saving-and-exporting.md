# Saving, exporting and recovery

[Back to the guide](index.md)

## Projects

A Cumadh project (`.cumadh`) keeps everything: every model with all its levels, sculpt layers,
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
saved. Before New, Open, Import or closing Cumadh, you are asked whether to save them
(**Save**, **Don't Save** or **Cancel**).

Saving and opening large projects shows a progress window. Keep projects in your own folders
(your documents or your network drive in a lab), not in Cumadh's install folder.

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
work from another sculpting program, see [Bringing your work from another sculpting program](moving-from-another-program.md).

## Autosave and crash recovery

While you have unsaved changes, Cumadh saves a recovery copy of your work in the background
every 5 minutes. In **Edit > Preferences > General** you can set **Autosave every** to any
time from 1 to 60 minutes, or untick **Autosave a recovery copy of unsaved work** to turn it
off. The copy never replaces your project file, and the status bar says when one was saved.
Saving the project deletes its recovery copies; so does quitting Cumadh normally.

If Cumadh closes unexpectedly, the next time you start it the **Recover Unsaved Work** window
lists the autosaved copies:

- **Recover** opens the selected copy as a new, unsaved scene called "*name* (recovered)", so
  you lose at most the last few minutes. Save it as a project straight away (**Save** asks
  where). If the newest copy cannot be read, Cumadh opens the one before it and says so in the
  status bar.
- **Discard** deletes the selected copy, after asking you to confirm. The other copies stay
  in the list.
- **Later** keeps the copies and asks again the next time Cumadh starts.

The window does not block Cumadh: you can look at what is open before you choose.

A copy marked **(older than your saved file)** belongs to a project that has been saved since
that copy was made. If you saved the project after recovering or redoing your work, you can
discard the copy. If you chose **Later**, then opened the project and saved it without your
lost work, the copy may still hold that work: recover it and compare. Cumadh never deletes a
recovery copy without asking, with one exception: a copy older than its saved file is deleted
when Cumadh starts once it is more than 30 days old.

Autosave is a safety net, not a replacement for saving: press `Ctrl+S` often.

Next: [Preferences](preferences.md)
