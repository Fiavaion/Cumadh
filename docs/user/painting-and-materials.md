# Painting and materials

[Back to the guide](index.md)

## Before you paint

Painting puts colour into image textures, so the model needs UVs. If it has none, use
**Mesh > UV > Auto UV…** first ([Remeshing and UVs](remesh-and-uvs.md)). The UV Layout panel
shows a model's UVs.

## Paint mode

Press **P** (Paint > Paint Mode). While paint mode is on, strokes paint instead of
sculpting. Cumadh switches the viewport to lit shading so you can see the paint, and applies the
**Painting** layout: the **Paint Tools** and **Material** tabs of the tool tray and **Paint
Layers** come to the front, and the Lights panel opens. The tool line in the status bar changes
to `Paint: …`. Choose a sculpt brush (or press P again) to sculpt again; the **Sculpting**
layout returns, unless you chose Custom in **Windows > Layout**.

## Channels

A material has channels: **Diffuse** (colour), Specular, Gloss, Bump, Normal, Reflection,
Emissive, Opacity and Incandescence. Choose the channel to paint in the Brush section of the
Properties panel (in paint mode).

A channel needs its textures before you can paint it: choose **Paint > Set Up Channel…** (or
the button in Properties or Paint Layers). Pick the **Size** (1024 to 8192 texels) and the
**Format**; the dialog shows how much memory a fully painted layer takes. If the model's UVs
use several UDIM tiles, each tile gets its own texture.

## Paint brushes

Choose one on the **Paint Tools** tab of the tool tray (a tile for each), in the Paint menu or
with **F3**; its settings are in the **Properties** panel:

| Brush | What it does |
|---|---|
| Paint Brush | Paints the colour, up to the brush's strength in one stroke |
| Airbrush | Sprays colour that builds up where dabs overlap |
| Dry Brush | Paints only the raised parts under the brush (set its **Dry Brush depth**) |
| Clone | Copies paint from another place, set by **Clone offset (U, V)** |
| Projection | Paints the stencil's image where the stencil lies |
| Paint Erase | Removes paint from the current layer |

**Size** and **Strength** work as for sculpting (for paint, strength is the opacity, or the
flow for the Airbrush). Click the colour button to choose a colour; **Recent** keeps the last
colours you painted with. Falloff, stamps, stencils, steady stroke and pen pressure work for
painting too: their sections in Properties, and the Stamps and Stencils tabs with their search,
Favourites and Recent, are the same as for sculpting ([Sculpting](sculpting.md)). Mirror does
not mirror paint strokes.

## Paint layers

The **Paint Layers** panel shows the layers of the current channel, top first:

- **New**, **Duplicate**, **Move Up**, **Move Down**, **Merge Down**, **Delete** and
  **Rename…**.
- **Visible**, **Locked** and **Opacity** (0–100 %).
- **Blend mode**: Normal, Multiply, Screen, Overlay, Add, Subtract, Darken, Lighten, Hard
  Light, Soft Light or Difference.

## Materials

The **Material** panel shows the current model's material. Tick a channel to use it; each has
a **Colour**, a **Value** and a **Texture** (**Load Texture…** for an image file, **Clear
Texture** to go back to the value). Bump has a **Height**, Normal a **Strength** and **Flip
green (Y down)** for DirectX-style normal maps, Emissive an **Intensity**. **Save Material…**
and **Load Material…** keep materials as files. Painted channels replace the texture in the
viewport.

Materials show only in lit shading: **View > Lit Shading (PBR)** (`L`). Without it, Cumadh shows
the model in a plain clay look (matcap), which is best for sculpting. See
[Shading and viewport filters](viewport.md).

## Lights

The **Lights** panel sets the lit shading's lighting: a key, fill and rim light (colour,
intensity, azimuth and elevation), whether they follow the camera, an environment image
(**Load Environment…** or **Default Studio**) with its rotation and intensity, **Exposure** and
**Tone mapping**. **Save Lights…** and **Load Lights…** keep a set-up as a file.

Next: [Extracting maps](map-extraction.md)
