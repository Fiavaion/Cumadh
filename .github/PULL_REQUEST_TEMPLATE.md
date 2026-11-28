<!-- One feature or fix per pull request. Title: `area: short imperative summary`. -->

## What this changes

<!-- What it does and why. Link the issue it closes, e.g. "Closes #12". -->

## How it was checked

<!-- The tests you ran, and for anything visible, what you looked at in the running app. -->

- [ ] Tests for the changed code pass (`ctest --preset <preset> -R <regex>`)
- [ ] `python tools/check_format.py` is clean
- [ ] A bug fix comes with a regression test
- [ ] A visible change (viewport, brushes, panels) was checked in the running app

## Rules from CONTRIBUTING.md

- [ ] `src/core`, `sculpt`, `bake`, `remesh` and `uv` still build without Qt or Vulkan
- [ ] Mesh edits go through the undo system
- [ ] Behaviour that mirrors Mudbox cites its section of `docs/MUDBOX_PARITY.md`
- [ ] No new dependency, or it was agreed in an issue first
- [ ] Nothing here comes from Autodesk or Maxon code, assets or documentation
