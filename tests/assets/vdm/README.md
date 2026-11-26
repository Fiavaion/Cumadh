# Vector displacement validation assets (PRD M4)

The PRD M4 must ("vector displacement map extracted from a known test asset, applied in
Blender (Cycles) and Maya (Arnold) with absolute-tangent settings, reproduces the
high-res surface within 0.5 % of bounding-box diagonal") is checked against assets that
are generated, not committed: they are procedural, and a few megabytes each.

- `cumadh_vdm_assets <folder> [levels=4] [size=1024]` (`tests/bake/vdm_assets_main.cpp`)
  writes the asset: `low.obj` (a 54-quad UV sphere, six UV islands in tile 1001),
  `high.obj` (its level 4 with detail along and across the surface), `vdm.1001.exr`
  (absolute tangent vector displacement), `normal.1001.exr` and
  `normal_coverage.1001.exr` (tangent space normal map), and `assets.json`. The maps are
  32-bit float EXR tiles named by the `<UDIM>` pattern (`src/io/image/udim.h`), written
  through io/image (ADR-015).
- `python tools/vdm_validate.py` builds nothing: it runs the newest `cumadh_vdm_assets`
  under `build/`, writes the asset to `build/vdm_assets/`, then applies it in Blender
  (Cycles) and Arnold (`kick`), and compares the normal map with a Blender bake. It
  prints PASS, FAIL or PENDING per check (PENDING names what to install).

No Mudbox output is committed here (MUDBOX_PARITY §6: proprietary output).
