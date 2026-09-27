# Claude Project Profile — Cré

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
  install, launch, import, sculpt with tablet, save `.cre`, reopen intact (PRD §6 M6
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
