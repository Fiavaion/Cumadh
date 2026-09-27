---
paths:
  - "src/app/**"
---
# Accessibility — Qt desktop (binding for any UI change)

Scope: `src/app/` is the only place Qt UI lives (main window, docks, viewport widget,
preferences, hotkeys). Ties to PRD §5 non-functional requirements: "all commands
reachable by keyboard; hotkeys fully remappable" and "i18n: strings externalised from
M1; English + Irish first." A UI change that fails these is not done, however good it
looks.

## Non-negotiables

- **Keyboard:** every command and dock control is reachable and operable by keyboard
  alone, in a logical tab order, with no traps. A visible focus indicator on every
  focusable widget. This is not optional polish — PRD §5 makes full keyboard
  reachability a **must**.
- **Hotkeys remappable:** every hotkey goes through the hotkey system + preferences
  dialog (PRD M1 deliverable), never hard-coded in a widget. Remap/import/export must
  keep working after the change.
- **Accessible names:** every control exposes a name via `QAccessible` (or
  `setAccessibleName`/`setAccessibleDescription`) — icon-only toolbar buttons and
  dock tabs especially. Use the native Qt widget before rolling a custom one; a custom
  widget needs its own `QAccessibleInterface`.
- **Contrast:** text and UI components ≥ WCAG 2.2 AA ratios (4.5:1 text, 3:1 UI/focus
  indicators) in every shipped colour theme (PRD M6 preferences include colour theme).
  Check on the actual rendered theme colours, not assumed ones.
- **No colour-only cues:** state (frozen/masked vertices, active layer, error) is never
  conveyed by colour alone — pair with an icon, label, or pattern.
- **i18n:** every user-facing string is externalised (Qt `tr()` / `.ts` files) from M1
  onward — no hard-coded English literals in new `src/app/` code. English + Irish are
  the two locales in scope for MVP.
- **HiDPI:** layouts and icons scale correctly under Qt's HiDPI support; no fixed-pixel
  layouts that break at high DPI scaling on lab or Mac hardware.

## How to verify (do this, don't assert it)

1. Tab through the changed surface end to end — reach every new control, see focus,
   confirm no trap.
2. Trigger the control via its hotkey and confirm it's remappable in the preferences
   dialog.
3. Check contrast on the actual rendered colours, in whichever theme(s) exist.
4. Confirm any new user-facing string is routed through `tr()`, not a literal.
5. State in the change summary which of these were checked and how.

<!-- This project has no existing accessible components to exempt yet (greenfield). Add
a "## This project" section here the first time a known exception is granted, with its
reason. -->
