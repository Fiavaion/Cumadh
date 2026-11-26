# Claude Project Profile — Cumadh

Bootstrap interview record, 2026-09-27. Read once; do not re-derive by re-interviewing.

## Interview answers

- **Q-focus:** B — desktop app.
- **Q-maturity:** A — greenfield.
- **Q-docs:** A + B — `docs/PRD.md`, `docs/ARCHITECTURE.md`, `docs/MUDBOX_PARITY.md`,
  `docs/RESEARCH.md`.
- **Q-risk:** balanced.
- **Q-autonomy:** highly autonomous.
- **Q-git:** private GitHub repo `Fiavaion/Cumadh`, branch `main`.
- **Q-done:** as CLAUDE.md § Success Metric — fresh Windows 11 lab image, silent
  install, launch, import, sculpt with tablet, save `.cumadh`, reopen intact (PRD §6 M6
  smoke test); interim gate is each milestone's PRD §6 must-list.
- **Q-tests:** standard — Catch2 unit tests + golden-image tests per PRD §7.
- **Q-llm:** D for the MVP — no LLM/AI features in scope until M10 (PRD §8), and M10 is
  explicitly local-only (Ollama / ONNX Runtime, no cloud), post-MVP.

## Decisions made in session on 2026-09-27

- Qt from vcpkg locally; prebuilt official Qt in CI, because 2-vCPU private runners
  can't build qtbase in reasonable CI time.
- Vulkan loader and headers from vcpkg; the LunarG SDK is used only for validation
  layers, not the loader/headers.
- `fast_float` added as a dependency for exact OBJ float parsing (bit-exact round-trip
  requirement, PRD M0 acceptance).
- Transitive dependency licences recorded (PRD/CLAUDE.md licence policy: MIT / BSD /
  Apache-2 / MPL-2 / LGPL-dynamic only, no GPL).
- No software-Vulkan smoke test on Windows CI (GPU-labelled tests excluded there; see
  CLAUDE.md § Testing).
- CI release presets configured from M1.
- `--smoke` console behaviour left as-is (no change requested).

## Decisions made on 2026-09-28 (M1 review)

- Tumble on object: "match Mudbox". The pivot click keeps the view still and sets only
  a pivot, separate from the look-at focus; tumbles orbit about it. Framing resets it,
  bookmarks store it, track/dolly/wheel leave it fixed in the world, dolly targets the
  focus (view centre), and ortho views use it the same way.
- Hotkey table selection: strengthen it. Selected rows use the palette Highlight fill
  (≥ 3:1 against the background) with black or white text (≥ 4.5:1), in every style
  and in light and dark schemes; checked by `cumadh --smoke-nav`.
- FBX import: separate objects by default, with a user option to combine them into one
  mesh. Units stay as the file has them (no answer given; revisit with MUDBOX_PARITY §12).
- Render thread: separate it "if that isn't too complicated". Done as ADR-006.
- Kept as built: numpad 1/3/7 (+Ctrl) ortho keys and Ctrl+Shift+T for Tablet Diagnostics;
  Preferences refuses to save conflicting shortcuts; Qt6::GuiPrivate for the Wintab switch
  and pen-event injection is accepted.
- CI workflow edits made during M1 (bench exclusion, timeouts): approved ("change it").

## Decisions made on 2026-09-29

- Object names made unique with zero-padded two-digit suffixes: `Eye`, `Eye_02`,
  `Eye_03` … `Eye_99`, then `Eye_100` (`NameAllocator`, ADR-007).
- FBX import shows the Import Options dialog on every import (as built).
- OBJ imports as one mesh; `o`/`g` groups are not split (as built).
- FBX units stay as the file has them (no conversion; closes the open question from
  2026-09-28, MUDBOX_PARITY §12).
- Start M2 while M1's remaining items are hands-on hardware checks only (recorded in
  `docs/STATUS.md`); OpenSubdiv added via vcpkg for multires.

## Decisions made on 2026-10-02 (M4 GPU paint slice)

- PRD M4 "8 k paint stroke latency <= 32 ms" (TD-011): the user chose "GPU painting +
  recommend NVIDIA". Painting runs on the GPU by default (ADR-023), the CPU path stays as the
  reference, the fallback and `--paint-cpu`. README's system requirements say "NVIDIA
  RTX-class GPU highly recommended (other Vulkan 1.3 GPUs supported, including Apple Silicon
  via MoltenVK)" with the measured numbers; the PRD's targets are unchanged (guidance, not a
  requirement).
- Ptex painting (PRD M4 **should**): the user chose "Defer to after M4" (2026-10-02). Not in M4;
  owned by the milestone after M4 that the user picks, recorded in `docs/STATUS.md` (M4 open
  items).

## Decisions made on 2026-10-03 (M4 review fixes)

- None by the user yet. Proposed for the user to confirm (`docs/STATUS.md` M4 review fixes):
  the normal-map threshold against Blender's bake (`tools/vdm_validate.py`: at least 99.9 % of
  interior texels within 1 LSB and none above 4 LSB).
