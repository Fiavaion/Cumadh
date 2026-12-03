# UI overhaul: spec for review (2026-12-03)

Status: **approved 2026-12-03** (owner): option A, the six slices of §4 as one phase
ending in the owner's hand test, Shift+Space and F3. Building. The mockup is
[ui-overhaul-mockup.html](ui-overhaul-mockup.html).

Owner's request (hand test, 2026-12-03): "there are a number of areas that are not very user
friendly and difficult to find, one example is the sculpt and paint tools, when I click on the
tab the options appear above the tabs, stamps stencils and brush presets are out of the way and
difficult to find, complete overhaul is needed."

## 1. What is wrong now (audit of the running app, 1920 x 1080, Dark theme)

| # | Problem | Where | Why it hurts |
|---|---|---|---|
| P1 | Every tab bar sits **below** its panel (Qt's default; `setTabPosition` is never called). Clicking "Sculpt Tools" changes the panel above the click. | all tabbed docks (`MainWindow::arrangeDocks`) | Content appears away from where the eye is; tabs read as a footer, not as a choice |
| P2 | The active brush's settings are split over three docks: size, strength and stroke in Sculpt Tools (right), its stamp options in Stamps (left), its falloff in Falloff (right, bottom). Stencil options are in a fourth. | right and left columns | The user has to know which panel holds which setting of the one brush they are using |
| P3 | Stamps, Stencils, Brush Presets, Material, Lights and UV Layout share one tab group in the left column; three start hidden. Only the front tab can be seen. | left column | "Out of the way and difficult to find"; a closed panel shows no hint it exists |
| P4 | The Stamps list is one big row per stamp (about 70 px each), so 7 of its 12 rows (None and 11 stamps) fit; Stencils and Presets likewise. No search, no favourites, no "recent". | Stamps, Stencils, Brush Presets | Browsing by scrolling; recognition is slow |
| P5 | Brushes are text-only buttons in a 5-column grid. Sculpt and Paint are separate docks tabbed in one place. | Sculpt Tools / Paint Tools | No visual cue per brush; mode change hides the other tray |
| P6 | Objects, Layers, Camera and Paint Layers share one tab group; the Camera panel (rarely used while sculpting) is a peer of Layers. | right column, top | The most used panel (Layers) competes with a rare one |
| P7 | No layout presets and no saved layout: the window starts in the same arrangement every time, and a panel the user moved is back next launch. MUDBOX_PARITY §1 requires "Layout presets: Sculpting, Painting, Custom; saveable". | `MainWindow` (no `saveState`) | A parity **must** not yet met; no "Reset layout" escape hatch |
| P8 | Panel commands live in View among view toggles; MUDBOX_PARITY §1's menus include **Windows**. | menu bar | Users look for panels under Window(s) in every other app |
| P9 | No way to find a command or brush by name. | - | "I can't find X" has no answer short of the user guide |
| P10 | The selected row in lists is a full-width saturated red bar (the accent), the same colour as the active brush button and the slider fill. | lists, buttons | Selection, activity and value all shout at once; the eye has no resting place |

## 2. Evidence (research summary)

A research pass compared Blender 4.x (sculpt and texture paint), ZBrush, Nomad Sculpt, 3DCoat,
Substance 3D Painter, Krita and Mudbox 2025, plus Nielsen's heuristics, NN/g on progressive
disclosure and Fitts's law, WCAG 2.2 AA, and Qt's QMainWindow docs. Caveat: only Qt's page
was fetched in that pass; the app descriptions are from the apps' manuals as known, to be
spot-checked before any claim is quoted in user docs.

The convergent patterns:

1. **One place for the active tool's settings, next to the picker, showing that tool only.**
   Krita's Tool Options docker, Blender's header tool settings plus the Properties Tool tab,
   Substance's Properties panel, Mudbox's own Properties window. (Fixes P2.)
2. **A visual library for brushes, alphas/stamps, stencils and presets**: thumbnail grids with
   search and tags (Substance's shelf, Blender's asset browser, Krita's resource docker), and
   a thumbnail button for the current stamp/stencil/preset inside the tool settings that opens
   the library as a popup. (Fixes P3, P4.)
3. **Tabs above their content**, few tabs per group, and a Window menu that lists and reveals
   every panel (Qt: `QMainWindow::setTabPosition(..., QTabWidget::North)`). (Fixes P1, P3, P8.)
4. **A quick popup at the cursor** for size, strength, falloff and stamp (Blender Shift+F / F,
   ZBrush spacebar, Krita F6), and **search for any command** (Blender F3). (Fixes P9.)
5. **Recognition over recall** (Nielsen 6): icons with labels, Recent and Favourites, tooltips
   that give name, hotkey and one line of what it does; **visibility of status** (Nielsen 1):
   the active tool, stamp and mirror named in one place.
6. **Progressive disclosure** (NN/g): essentials first (size, strength, falloff, stamp),
   advanced groups collapsed and remembered.
7. **Workspaces / layout presets** that follow the mode (Blender workspaces, Krita workspaces,
   3DCoat rooms, Mudbox layouts), with Reset.
8. **Accessibility unchanged as a floor**: keyboard reach, visible focus, 4.5:1 text and 3:1
   UI contrast in both themes, no colour-only state, an accessible name on every icon button
   (`.claude/rules/accessibility.md`).

## 3. Two layouts to choose between

Both keep: single window, every panel dockable and closable, both themes, all hotkeys and
their remapping, the menus' commands, i18n, keyboard reach.

### Option A: Mudbox shell, done properly (recommended)

Keeps MUDBOX_PARITY §1 to the letter, and adds the patterns above where §1 is silent.

- **Bottom tray** (full width under the viewport), tabs on top: **Sculpt Tools**, **Paint
  Tools**, **Stamps**, **Stencils**, **Brush Presets**, **Materials** (Falloff was here in the
  first draft; from S2 its curve editor lives in Properties, so the tray has no Falloff tab). Tools are
  icon + label tiles; libraries are thumbnail grids with a search box, Favourites and Recent
  first. The tray is resizable. As built (S4b): the 18 sculpt tiles sit in one row from about
  1300 px of tray width and in balanced rows (nine and nine) below that, so every brush stays in
  view without scrolling (the 640 x 690 narrow-window check needs all 18 visible).
- **Right column, top: Properties**, the active tool's settings and only those, in collapsible
  sections: *Brush* (size, strength, spacing, steady stroke, smoothing), *Stamp* (thumbnail
  button + its options), *Stencil* (thumbnail button + options), *Falloff* (curve thumbnail +
  editor), *Mirror*. The thumbnail buttons open the same library as a popup at the button.
- **Right column, bottom: Layers** (sculpt layers in sculpt mode, paint layers in paint mode)
  and **Objects**, tabs on top. As built (S1): three tabs, **Layers**, **Paint Layers** and
  **Objects**, and the mode brings its layers tab to the front; one tab that swaps its
  contents by mode would hide the other mode's layers. Camera, Lights, UV Layout and Tablet Diagnostics open from
  the Windows menu as floating or docked panels, closed by default.
- **Windows menu** (new; View keeps view toggles): every panel, then *Layout: Sculpting /
  Painting / Custom*, *Save Layout as Custom*, *Reset Layout*. Sculpt mode and paint mode
  switch to their layout unless the user chose Custom. The layout is saved on quit.
- **Quick popup** (Shift+Space, remappable): size, strength, falloff and stamp at the cursor.
- **Find command** (F3, remappable): type to find any menu command, brush, stamp, stencil,
  preset or panel; Enter runs or shows it; each result shows its hotkey.
- **Status line**: active tool, stamp, stencil and mirror mode, left of the existing object text.

### Option B: modern editor layout (Blender / Substance style)

Departs from MUDBOX_PARITY §1 (tool trays at the bottom), so it needs a parity amendment.

- **Left toolbar**: a vertical strip of brush icons (sculpt or paint set by mode).
- **Top tool bar** under the menus: the active tool's essentials (size, strength, falloff,
  stamp, stencil, mirror) as compact fields and thumbnail buttons.
- **Right column**: Properties (the rest of the tool's settings), Layers and Objects.
- **Bottom shelf**: Stamps, Stencils, Brush Presets, Materials as one filtered browser.
- Windows menu, layouts, quick popup, Find command and status line as in A.

Why A is recommended: it meets the parity spec the PRD binds, it fixes every problem in §1
(P1 to P10), Mudbox users and lecturers find tools where Mudbox puts them, and the bottom tray
is edge-adjacent, a large Fitts target. B saves some vertical space for the viewport but moves
every tool away from where Mudbox-trained users expect it, and changes the parity spec.

## 4. Build plan (option A), one phase of six slices

| Slice | What | Main files | Estimate |
|---|---|---|---|
| S1 | Shell: tabs on top everywhere; the new arrangement (bottom tray, Properties, Layers/Objects); Windows menu; layout presets Sculpting / Painting / Custom with `saveState`/`restoreState`, Reset Layout, mode switching the layout; old View panel commands moved, hotkeys kept | `main_window*.cpp`, new `layout_presets.{h,cpp}` | 1 d |
| S2 | Properties panel: one panel for the active tool's settings (brush, stamp, stencil, falloff, mirror) in collapsible remembered sections; the old per-dock settings removed | new `properties_dock.{h,cpp}`, `brush_dock`, `paint_tools_dock`, `stamp_dock`, `stencil_dock`, `falloff_dock` | 1.5 d |
| S3 | Libraries: thumbnail grids with search, Favourites and Recent for stamps, stencils, presets; thumbnail buttons in Properties opening them as popups | `stamp_dock`, `stencil_dock`, `preset_dock`, new `library_view.{h,cpp}` | 1.5 d |
| S4 | Tool tiles: a **representative thumbnail** for each brush (owner request 2026-12-03): rendered by a generator tool that runs the brush's own stroke across a small subdivided patch with Cumadh's sculpt code and shades it (paint brushes: a stroke on a swatch), committed as PNGs with a `--check` mode like the starters'; Cumadh's own output, nothing copied; label under it; tooltips with name, hotkey and one line everywhere; calmer selection colours (P10) within the contrast rules | `brush_dock`, `paint_tools_dock`, `assets/icons/`, `colour_theme.cpp` | 1 d |
| S5 | Quick popup (Shift+Space) and Find command (F3), both remappable, keyboard-complete | new `quick_popup.{h,cpp}`, `command_search.{h,cpp}`, `hotkeys` | 1 d |
| S6 | Status line; tutorial steps and the user guide updated for the new places; hotkeys page regenerated; smoke checks moved to the new layout; screenshots | `tutorial_*`, `docs/user/*`, smoke checks | 1 d |

About 7 working days, two or three sessions. Then one gate: build, the affected smokes per
slice, the full suite once at the end (when the owner asks), one fresh-context review, and the
owner's hand test from a new MSI.

## 5. Risks

- Many smoke checks assume today's dock places (narrow windows TD-079, hotkey focus, the
  tutorial's panel steps, dialog fit). Each slice moves its checks with it.
- A saved layout from one version may not fit the next: `restoreState` is versioned, and a
  mismatch falls back to the preset (never a broken window).
- Brush icons are new artwork: Cumadh's own simple shapes, nothing taken from Mudbox, ZBrush
  or Blender (CLAUDE.md "Things to avoid").
- Settings tests must keep writing outside `%LOCALAPPDATA%\Cumadh` (the saved layout lives in
  the same settings store the app already uses; tests point it at a temporary folder).

## 6. Decisions (owner, 2026-12-03)

Answered: 1. option A; 2. yes, one phase of six slices, then the hand test; 3. Shift+Space
and F3. The questions as asked:


1. Option A (Mudbox shell, recommended) or option B (needs a MUDBOX_PARITY §1 amendment)?
2. The plan in §4 as one phase, stopping after S6 for your hand test?
3. Keys: Shift+Space for the quick popup and F3 for Find command (both free today)?
