# Levels and layers

[Back to the guide](index.md)

## Subdivision levels

A model starts at level 0, its base mesh. Each new level splits every face into four, so you
can sculpt finer detail. You can go back down to a lower level to make broad changes, and the
detail on the higher levels follows.

| Command | Key | Mesh menu |
|---|---|---|
| Add a level | `Shift+D` | Add New Subdivision Level |
| Show the next higher level | `Page Up` | Step Up a Level |
| Show the next lower level | `Page Down` | Step Down a Level |
| Delete the highest level | | Delete Highest Level |
| Make the shown level the base | | Delete Lower Levels |

The status bar shows the level you are on, for example `Head: level 2 of 0–3`
("(working…)" while a level is being built). The Objects panel shows the same.

Each level has four times as many faces as the one below it, so memory runs out quickly. If
a new level would not fit in memory, Cumadh says so and does not add it.

## Sculpt layers

Sculpt layers keep strokes apart so you can fade them, hide them or remove them later, like
layers in a painting program. They belong to a subdivision level, so they need level 1 or
higher.

In the **Layers** panel (or **Mesh > Sculpt Layers**):

- **New** adds an empty layer on top. Strokes go to the current (highlighted) layer. The first
  row, **Base (no layer)**, sends strokes to the level itself.
- **Opacity** fades a layer from -100 % to 100 %. In Mudbox this is the layer's strength.
  Negative values turn the layer's effect inside out.
- **Visible** hides or shows a layer; **Locked** stops strokes from changing it.
- **Duplicate**, **Move Up**, **Move Down**, **Merge Down** (into the layer below, or into the
  base) and **Delete** (also the `Delete` key while the Layers panel has focus), and
  **Rename…**.

Changing a lower level does not lose a higher level's layers: their detail sits on the new
surface.

Next: [Painting and materials](painting-and-materials.md)
