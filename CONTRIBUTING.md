# Contributing to Cumadh

Thank you for looking. Cumadh is a small project aimed at art and design students, and it is
also meant to be a codebase people can learn from, so clear code matters more here than
clever code.

## Before you start

- **Bugs and small fixes:** open an issue or send a pull request directly.
- **Features:** open an issue first. The scope up to the first release is fixed in
  [docs/PRD.md](docs/PRD.md) (milestones M0 to M6); anything in its later roadmap is
  deliberately deferred, and a pull request for it is likely to wait.
- **Security problems:** do not open a public issue; see [SECURITY.md](SECURITY.md).

## Building and testing

The build steps are in the [README](README.md#building-from-source). Then:

```
ctest --preset windows-msvc-debug -R <regex>    # the tests for what you changed
ctest --preset windows-msvc-debug               # everything, once, before you send it
python tools/check_format.py                    # clang-format 23; add --fix to apply
```

Tests labelled `gpu` need a real GPU and are skipped on CI's Windows and macOS runners. A
change you can see (viewport, brushes, panels) should also be checked in the running app,
not by tests alone.

## Rules for a change

- **One feature or fix per pull request**, with a regression test for each bug fixed.
- **Commit messages:** `area: short imperative summary`, for example
  `sculpt: add Wax brush falloff`.
- **Layering:** `src/core`, `src/sculpt`, `src/bake`, `src/remesh` and `src/uv` must build
  without Qt or Vulkan. OS-specific code lives only in `src/platform`. Rendering code does
  not go in `core`, and UI state does not go in `sculpt`.
- **Mesh edits go through the undo system** (`core/undo`); the UI never writes vertices
  directly.
- **Mudbox parity:** behaviour that mirrors Mudbox cites the section of
  [docs/MUDBOX_PARITY.md](docs/MUDBOX_PARITY.md) it implements, in a comment.
- **Files stay under about 800 lines.**
- **Dependencies:** ask in an issue first. Only MIT, BSD, Apache-2.0, MPL-2.0 or
  dynamically linked LGPL libraries are accepted; GPL is not.
- **No Autodesk or Maxon material:** no code, assets, icons, shaders or documentation text
  from Mudbox or ZBrush, and nothing obtained by reverse-engineering their binaries.
  Behavioural parity comes from using the programs and reading public documentation.

[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) explains the module layout and the reasons
behind the larger decisions.

## Licence of contributions

Cumadh is licensed under Apache-2.0. By sending a pull request you agree that your
contribution is licensed under the same terms (section 5 of the [LICENSE](LICENSE)), and you
confirm that you have the right to submit it.
