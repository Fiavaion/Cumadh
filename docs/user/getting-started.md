# Getting started

[Back to the guide](index.md)

## The window

Cumadh has one main window:

- **The viewport** in the middle shows your model. You sculpt and paint here.
- **The menu bar**: File, Edit, Mesh, Sculpt, Paint, View, Windows and Help.
- **The tool tray** under the viewport: Sculpt Tools, Paint Tools, Stamps, Stencils, Brush
  Presets and Material, as tabs.
- **Down the right:** the **Properties** panel at the top, with every setting of the brush you
  are using; under it Layers, Paint Layers and Objects, as tabs (Camera, Lights and UV Layout
  open there too). While the tutorial runs, its panel sits between Properties and Layers. The
  tabs are above their panels; click a tab (or use the Windows menu) to bring one to the front.
  You can drag a panel by its title to another place, or float it as its own window.
- **The status bar** at the bottom shows messages on the left. On the right it shows the **tool
  line** and, at the far end, the current model's subdivision level, for example
  `Head: level 2 of 0–3`.

### The tool line

The tool line says what your next stroke will do, in words, for example
`Sculpt: Wax · Stamp: Noise · Stencil: none · Mirror: World X`. It follows the brush you
choose, the stamp and stencil you pick, the mirror mode and the switch between sculpting and
painting (`Paint: Airbrush · …`). In a narrow window it drops the stencil, then the stamp, then
the mirror, so the level text always stays whole. Point at the line to read all of it.

### The panels

| Panel | What it is for |
|---|---|
| Objects | The models in the scene; tick a box to show or hide one |
| Layers | Sculpt layers of the level you are on |
| Camera | Field of view, clipping and camera bookmarks |
| Properties | Every setting of the current brush, in sections: Brush, Stamp, Stencil, Falloff, Stroke and Mirror |
| Sculpt Tools | The sculpt brushes |
| Paint Tools | Paint Mode and the paint brushes |
| Paint Layers | Paint layers of the current channel, with blend modes |
| Stamps | The library of images that shape each dab of a brush, as pictures with search, Favourites and Recent |
| Stencils | The library of images to lay over the viewport and mask your strokes (pictures, search, Favourites, Recent) |
| Brush Presets | Saved brush settings (pictures, search, Favourites, Recent) |
| Material, Lights | The model's material and the lighting (for lit shading and painting) |
| Viewport Filters | Shading mode, matcap, wireframe, ambient occlusion and cavity ([more](viewport.md)) |
| UV Layout | The model's UVs |
| Tutorial | The first-run tutorial's steps |

### The Windows menu

- **Windows > *name* Panel** shows any panel and moves the keyboard focus into it.
- **Windows > Falloff Panel** opens the Falloff section of Properties.
- **Windows > Close Panel** closes the panel that has the focus.
- **Windows > Layout** arranges every panel at once (see below).

### The Properties panel

Properties shows the settings of the brush you are using and nothing else: the sculpt brush in
sculpt mode, the paint brush in paint mode. Its title says which. Each section has a heading
with an arrow; click it, or press `Space` or `Enter` on it, to show or hide the section.
**Brush**, **Stamp** and **Falloff** start open; **Stencil**, **Stroke** and **Mirror** start
closed. Cumadh remembers which sections you left open. The **Stamp** and **Stencil** sections
start with a button showing the current image: press it to choose another in the Stamps or
Stencils library.
A letter key with **Alt** that belongs to a control in a closed section opens the section and
moves the keyboard focus to that control.

### Finding a command

Press **F3** (**Help > Find Command**) and type a few words of what you want, in any order:
"reset lay" finds **Windows > Layout > Reset Layout**. It finds every menu command, every sculpt
and paint brush, every stamp, stencil and brush preset, and every panel. Each result shows where
it lives and its key. `Up` and `Down` move through the results, `Enter` runs the one you are on
(a brush becomes the current brush, a stamp or preset goes to the brush you are using, a panel
opens) and `Esc` closes the list. A command that cannot run just now is greyed and marked
"unavailable now". Both F3 and the quick popup's `Shift+Space` (see Sculpting) can be changed
in **Edit > Preferences** like every hotkey.

**Windows > Layout** arranges the panels: **Sculpting** (Sculpt Tools and Layers in front),
**Painting** (Paint Tools, Material and Paint Layers) or **Custom**, the arrangement you kept
with **Save Layout as Custom**. Cumadh switches to Painting when you turn on paint mode and back
to Sculpting when you leave it, unless you chose Custom. **Reset Layout** puts every panel back
where the chosen layout has it. The panels are as you left them the next time Cumadh starts.

**Windows > Layout > Sculpting** and **Painting** are made by Cumadh, so they never go out of
date. **Save Layout as Custom** keeps the arrangement you have now; **Custom** brings it back.

The tabs of the tool tray share one place, like Mudbox's tool trays: when the viewport has
the keyboard focus (click in it), `Tab` brings the other one to the front (**View > Next Tool
Tray**). In panels and dialogs `Tab` moves the keyboard focus as usual; from the viewport,
`Ctrl+Tab` moves it to the panels and `Shift+Tab` back.

## Moving around the model

Cumadh uses Mudbox's navigation by default (the Maya scheme):

| Do this | To |
|---|---|
| `Alt` + left drag | Tumble (orbit) around the model |
| `Alt` + middle drag | Track (pan) |
| `Alt` + right drag | Dolly (zoom in and out) |
| Mouse wheel | Zoom toward the cursor |
| `F` | Frame the selected model |
| `A` | Frame everything |
| `Space` | Switch between perspective and orthographic |
| Numeric keypad `1`, `3`, `7` | Front, right and top views (`Ctrl` for the opposite side) |
| `Ctrl+1` … `Ctrl+9` | Store a camera bookmark |
| `1` … `9` | Go back to a stored bookmark |

If you prefer ZBrush-style or Blender-style mouse controls, choose another scheme in
**Edit > Preferences > Interface** ([Preferences](preferences.md)). The
[Hotkeys](hotkeys.md) page lists each scheme's mouse buttons.

**Tumble on object:** with this preference on, `Alt` + middle click on the model makes that
point the centre you tumble around.

## Opening a model

- **File > New From Starter** starts from a ready-made model, with no file to find. It has
  three submenus:
  - **Primitives**: a sphere, cube, plane, cylinder and torus, all quads of even size, with UVs,
    so they subdivide cleanly and take paint without Auto UV.
  - **Humans**: heads, a skull, male and female bodies, hands and feet, realistic and stylised,
    with a planar head and skull for blocking in the big forms. These are Blender Studio's base
    meshes, free to use for anything (CC0).
  - **Animals**: a dog, cat, horse, cow, pig, bear, rabbit, bird and fish. Each is one closed
    piece of even quads with UVs, and the same on both sides, so symmetry finds every partner.

  Starters are in real-world size, in metres.
- **File > Import…** (`Ctrl+I`) opens a mesh: OBJ, FBX, PLY or STL. An FBX file can hold
  several meshes; Cumadh asks whether to keep them as separate objects or combine them into one.
- **File > Open Project…** (`Ctrl+O`) opens a Cumadh project (`.cumadh`) with everything you did:
  levels, layers, paint, materials, lights and camera.
- You can also open a file by double-clicking a `.cumadh` file, or by starting Cumadh with a file
  name: `cumadh head.obj`.

Importing or starting from a starter replaces the current scene. If you have unsaved changes, Cumadh asks first whether to
save them.

Good meshes to sculpt are made of quads (four-sided faces) of even size. If yours is a scan or
is made of triangles, try **Mesh > Remesh…** ([Remeshing and UVs](remesh-and-uvs.md)).

## Undo

**Edit > Undo** (`Ctrl+Z`) and **Edit > Redo** (`Ctrl+Y`, or `Ctrl+Shift+Z`) work for strokes,
levels, layers, freezing, remeshing and Auto UV. The menu item names the step it will undo.

## The tutorial

**Help > Start Tutorial** opens a practice head and the **Tutorial** panel, which also opens by
itself the first time you start Cumadh. It sits under Properties, so the panels its steps name
stay in view. **Back**, **Skip Step** and **Restart** are along its top and never scroll away.
Each step tells you what to do; when you have done it in the viewport or the panels, the panel
ticks the step and shows the next one. **Skip Step** leaves a step you already know, **Back**
returns to the previous one and **Restart** begins again. If you close the panel,
**Help > Start Tutorial** brings it back where you left off.

Next: [Sculpting](sculpting.md)
