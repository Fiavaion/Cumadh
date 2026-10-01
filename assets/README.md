# Assets

Data files Cré ships with. Everything here is Cré's own work and is licensed under
Apache-2.0, like the rest of the repository (see `LICENSE`).

## stamps/ and stencils/

The default stamp and stencil libraries (MUDBOX_PARITY §5): 8-bit greyscale PNGs
(white = full effect, black = none) plus an `index.json` in the `cre-alpha-library`
format (`src/sculpt/alpha_library.h`) giving each image's name, description and tags.

- `stamps/`: 256 x 256 alphas faded to black at the border, so one dab leaves no
  square edge: Round Soft, Round Hard, Square, Noise, Crater, Scales, Fabric,
  Skin Pores, Wrinkles, Rocks, Cracks.
- `stencils/`: 512 x 512 seamlessly tileable images for the stencil's Tile option:
  Noise, Scales, Fabric, Skin Pores, Rocks, Cracks.

They are **generated**, not drawn by hand: `python tools/gen_stamps.py` rewrites them
all, and `python tools/gen_stamps.py --check` fails if a committed image's pixels or an
index differ from what the script draws. Change them only through the script.

The libraries follow the *kinds* of alpha a sculpting program usually offers; the
images themselves are drawn from integer-hash noise, distance fields and simple
patterns. No Autodesk (or other third-party) alpha, stamp, stencil or icon was copied,
traced or used as a reference image.
