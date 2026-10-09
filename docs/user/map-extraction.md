# Extracting maps

[Back to the guide](index.md)

**Mesh > Extract Texture Maps…** bakes the detail of a high level (or of another model) into
images that a game engine or renderer applies to a low-resolution mesh. The target needs UVs.

## Target and source

- **Target model** and **Target level**: the mesh the maps are for, usually level 0 or 1.
  **Smooth target model** and **Smooth target UVs** treat it as subdivided, as most renderers
  do.
- **Source**: **Same model, higher level** (the usual case) or **Another model**, with its
  **Source level** (the highest by default).

## Method

- **Subdivision** follows the levels of the same model exactly. **Ray casting** looks for the
  source surface along each point's normal, which also works between different models.
- **Best guess** chooses how far to look. Turn it off to set the **Search distance** yourself,
  and choose which hit to keep when the rays find several surfaces.

## Maps

Tick the maps you want; they are all made in one go.

| Map | Options |
|---|---|
| Normal map | Tangent space or object space; flip green (DirectX) or red |
| Displacement map | Normalise to 0–1, midpoint, scale |
| Vector displacement map | Absolute tangent, Tangent (relative), Object or World space |
| Ambient occlusion | Number of rays, occlusion distance |
| Cavity | Number of rays, cavity reach |

## Output

- **Image size** per UDIM tile (512 to 8192), **Antialiasing** (1×, 2× or 4×) and **Edge
  padding** (how far colour bleeds past the UV edges, to hide seams).
- **UDIM tiles**: leave it empty for every tile the UVs use.
- **Bit depth** (8-bit, 16-bit or 32-bit float) and **Format** (OpenEXR, TIFF or PNG).
  The default, 32-bit float OpenEXR, keeps the full range of displacement and vector
  displacement maps; 8-bit PNG is fine for normal, occlusion and cavity maps.
- **Output folder** and **Base name**; the **Files** line shows the names that will be
  written.
- **Apply the normal map to the material** puts the new normal map on the target's material,
  so you can check it in lit shading straight away.

Click **Extract**. The maps are made in the background; the status bar says when they are
done.

Next: [Remeshing and UVs](remesh-and-uvs.md)
