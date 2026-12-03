# Sculpting

[Back to the guide](index.md)

Drag with the left mouse button (or press with the pen) on the model to sculpt. Each brush
moves the surface in its own way; the **Properties** panel shows the current brush's
settings.

## Brushes

Choose a brush on the **Sculpt Tools** tab of the tool tray (a tile with a picture for each
brush) or in the **Sculpt** menu, or press **F3** and type its name. None has a key by default;
you can give each one a key in Edit > Preferences > Hotkeys. The tool line at the right of the
status bar always names the brush, stamp, stencil and mirror in use.

| Brush | What it does |
|---|---|
| Sculpt | Raises the surface (Ctrl digs in) |
| Smooth | Relaxes the surface |
| Grab | Picks up the surface under the cursor and moves it with the cursor |
| Pinch | Pulls the surface toward the stroke's centre line |
| Flatten | Flattens onto the plane where the stroke started |
| Foamy | Builds soft, rounded volume |
| Spray | Scatters small dabs at random |
| Repeat | Presses the brush's stamp again and again along the stroke |
| Imprint | Presses one stamp where you click |
| Wax | Builds clay-like layers that level off softly |
| Scrape | Cuts high points down |
| Fill | Fills low points up |
| Knife | Cuts a sharp crease |
| Smear | Slides the surface along itself |
| Bulge | Inflates the surface |
| Amplify | Exaggerates fine detail |
| Contrast | Pushes highs higher and lows lower |
| Freeze | Paints frozen areas (see below) |

### Keys while you sculpt

- Hold **Ctrl** as you start a stroke to invert the brush (dig in instead of raising, deflate
  instead of inflate).
- Hold **Shift** to smooth with any brush.
- Pressing **Alt** during a stroke ends it, so you can navigate straight away.

## Size and strength

- **Size** is the brush radius in screen pixels; **Strength** runs from 0 to 100.
- Use the sliders in the Brush section of Properties, or press **B** (size) or **M**
  (strength) and then drag left or right in the viewport.
- **Ctrl** + middle drag changes the size and **Ctrl** + right drag the strength, as in
  Mudbox (when your navigation scheme does not use those buttons).
- Each brush remembers its own size and strength.
- Press **Shift+Space** (**Sculpt > Quick Brush Settings**) for a small window at the pointer
  (or in the middle of the viewport when the pointer is elsewhere) with the brush's **Size**,
  **Strength**, **Falloff** and **Stamp**. The keyboard focus starts on Size, so you can type a
  size straight away; `Tab` moves round its controls, **Edit Curve…** opens the falloff curve in
  Properties, and the Stamp button opens the stamp library. `Esc`, `Shift+Space` again or a click
  outside closes it, and the focus goes back to the viewport. It changes the same settings as
  Properties, so both always agree. In paint mode it shows the paint brush's settings. It does not
  open while a stroke is being applied: let go first.

The Brush section also has **Dab spacing** (how far apart the dabs of a stroke are). The
**Stroke** section has **Steady stroke** with its **String length** (the brush trails behind
the cursor for clean, smooth lines) and **Stroke smoothing**.

## Pen pressure and falloff

The **Falloff** section of Properties shows the brush's curves (**Windows > Falloff Panel**
opens it). Choose one in **Curve**:

- **Falloff**: how strong the brush is from its centre (left) to its edge (right). Pick a
  shape from **Preset** (Smooth, Linear, Soft, Dome, Sharp, Needle, Plateau, Hard Edge, Flat,
  Terrace, Ring, Rim) or edit the curve.
- **Strength on pressure** and **Size on pressure**: how pen pressure changes strength and
  size. Tick the boxes of the same names to use them.

To edit a curve, drag its points; click on the graph to add a point (up to eight);
right-click an inner point to delete it. With the keyboard: Tab selects points, the arrow keys
move them, Insert adds one and Delete removes one. **Reset** puts the preset back.

## Mirror

Mirror sculpts both sides at once. Press **X**, **Y** or **Z** to mirror across the world's
X, Y or Z plane (press the same key again to turn it off), or choose a mode in
**Sculpt > Mirror Mode** or the **Mirror** section of Properties:

- **X (World)**, **Y (World)**, **Z (World)**: across the scene's planes.
- **Local X**, **Local Y**, **Local Z**: across the model's own planes.
- **Tangent** and **Topological**: follow the mesh itself, for models that are symmetrical but
  posed or moved. For Topological, use **Find Centre Edge**, or **Pick Centre Edge** and then
  click an edge on the model's centre line.

The line under the Mirror choice tells you what is mirrored, or why it is not, and the tool
line in the status bar shows the mode, for example `Mirror: World X`.

## Stamps

A stamp is a greyscale image that shapes each dab of the brush (white is full effect, black
none). The quickest way to change it is the stamp button in the **Stamp** section of
Properties: it shows the brush's stamp and opens the stamp library next to the button. Click a
picture, or move with the arrow keys and press Enter; **Esc** or a click outside closes it
unchanged, and **Show in Tray** opens the **Stamps** tab of the tool tray instead, which
shows the same library. **None (no stamp)** comes first and turns the stamp off. The tool line
shows the stamp in use, for example `Stamp: Noise`.

Every library (stamps, stencils and brush presets) works the same way:

- Type in the search box to see only the items whose name or tags hold every word you type
  (try "pattern" or "organic" for stamps). Down moves into the pictures; Esc clears the search.
- **Favourites** come first: right-click a picture and choose **Add to Favourites**, or press
  **Ctrl+D** while it has the keyboard focus (**Edit > Add to or Remove from Favourites**, which
  is available while a library has the focus; remappable in Preferences). A star in the picture's
  corner marks a favourite.
- **Recent** lists the last six you chose, newest first.
- A tick in the corner marks the one in use.

The Stamp section also sets the stamp's **Rotation** (Fixed angle, Follow stroke or Random),
**Angle**, **Scale**, random rotation, scale and strength, **Random flip**, **Invert stamp**,
**Fade** and its spacing. **Add Images…** on the Stamps tab adds your own PNG, TIFF or EXR
images to the library.

## Stencils

A stencil is an image laid over the viewport: wherever it is dark, your strokes have less
effect. It works with sculpt and paint brushes.

- Choose a stencil with the stencil button in the **Stencil** section of Properties, which
  opens the stencil library next to it, or on the **Stencils** tab of the tool tray. **Q** shows
  or hides it; a hidden stencil does nothing. The tool line shows the stencil's name
  (`Stencil: none` without one).
- Hold **S** and drag in the viewport: the left button moves the stencil, the middle button
  turns it and the right button scales it.
- The Stencil section of Properties has **Show stencil**, **Invert stencil**, **Tile
  stencil**, **Opacity**, position, angle, scale and **Fit to View**.

## Brush presets

The **Brush Presets** tab of the tool tray keeps brush settings (size, strength, falloff, stamp…) under a
name; each picture shows the preset's falloff. **Save Current Brush…** saves the brush you are
using; **Load** (or Enter, or a double click) brings the chosen preset back; **Export…** and
**Import…** move presets between computers as files. The **Preset** button at the top of the
**Brush** section of Properties names the preset the brush was last given and opens the presets
library next to it: choosing one there loads it.

## Freezing (masking)

Frozen parts of the model do not move, whatever brush you use. They are tinted blue and
striped, so you can see them on any colour.

- Choose the **Freeze** brush and paint over the area to freeze. Hold **Ctrl** to unfreeze,
  **Shift** to soften the edge of the frozen area, **Ctrl+Shift** to invert it.
- **Mesh > Freeze** has **Invert Freeze**, **Clear Freeze**, **Freeze by Curvature…**
  (freezes the parts that curve more than a value you choose) and **Freeze Border** (freezes an
  open mesh's edge so it stays joined).
- **Show Freeze** hides or shows the blue overlay, and **Freeze Overlay Opacity…** sets how
  strong it is.

Freezing belongs to the level you are on.

Next: [Levels and layers](levels-and-layers.md)
