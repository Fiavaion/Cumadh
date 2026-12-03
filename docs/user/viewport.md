# Shading and viewport filters

How the model looks in the viewport changes nothing in the model or in what you export. Pick
whatever helps you see the shape you are working on.

## Shading modes

**View > Shading** has three modes. One is always on.

| Mode | Key | What it shows |
|---|---|---|
| **Matcap Shading** | | A lit sphere picture wrapped onto the model. Quick and even, and best for sculpting. This is the default. |
| **Lit Shading (PBR)** | `L` | The model's material and paint under the lights of the **Lights** panel. Use it to paint and to check materials. |
| **Flat Shading** | | Every triangle in one flat tone, in the matcap's clay colour with its key light. Use it to see the mesh's facets, for example before and after a remesh or on a low level. |

`L` switches between lit shading and matcap shading. Matcap Shading and Flat Shading have no key
at first. You can give them one in **Preferences > Hotkeys**.

Wireframe (`W`) and frozen areas show in every mode. Paint shows only in lit shading.

## Matcaps

**View > Matcap** chooses the matcap that matcap shading uses:

- **Clay**: warm and soft, the default.
- **Red Wax**: deep red with a soft sheen, good for reading forms.
- **White Porcelain**: bright and glossy. Fine detail shows in its highlights.
- **Dark Slate**: dark blue-grey with a cool rim.
- **Cavity Grey**: neutral grey with strong contrast between light and shadow.

Flat shading always uses the Clay colour. Cumadh remembers your matcap the next time it starts.

## Viewport filters

**View > Viewport Filters** has two effects. You can use them in every shading mode. Both are
off at first, and Cumadh remembers them.

- **Ambient Occlusion** darkens creases, folds and places that light reaches less, such as the
  corners of the eyes, under the chin, and where two forms meet. It works like the ambient
  occlusion map in [Extracting maps](map-extraction.md), but it is worked out from the view
  every frame and is not saved.
- **Cavity** darkens crevices and lightens ridges, so fine detail such as wrinkles and pores
  stands out.

The filters shade only the model. The grid, the wireframe, the brush cursor and guide curves
are drawn over them unchanged. Ambient occlusion also darkens frozen areas, but their stripes
stay visible.

Both filters follow the model's smooth shading, and both measure in proportion to the model's
size, so they look the same as you zoom in and out. On a very coarse mesh, such as a level 0
base mesh, cavity can show soft patches across its largest triangles. Subdivide the mesh, or
turn the cavity strength down.

## The Viewport Filters panel

**Windows > Viewport Filters Panel** opens a panel with every setting in one place:

- **Shading**: Matcap, Lit (PBR) or Flat.
- **Matcap**: a picture of each matcap. Click one, or move to it with the arrow keys.
- **Wireframe**.
- **Filters**: **Ambient occlusion** with its **Strength** and **Radius**, and **Cavity** with
  its **Cavity strength**.

The radius is a percentage of the size of the scene, so the same setting suits a small model
and a large one. Raise it for broad, soft shadows. Lower it to keep the shadows in tight
creases.

The panel is closed at first. You can dock it anywhere, like the other panels (see
[Getting started](getting-started.md)).

## Speed

Matcap and flat shading are the fastest modes. The filters add a little work to each frame,
and nothing while they are off. If the viewport feels slow on an older graphics card, turn
them off first.
