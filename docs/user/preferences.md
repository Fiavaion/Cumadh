# Preferences

[Back to the guide](index.md)

**Edit > Preferences…** (`Ctrl+,`; on a Mac it is in the application menu) opens the
preferences. Changes
apply when you click **OK**.

## Interface

- **Navigation scheme**: **Maya** (the default, as in Mudbox), **ZBrush** or **Blender**. The
  text under the list shows the chosen scheme's mouse buttons; the [Hotkeys](hotkeys.md) page
  lists all three.
- **Tumble on object**: clicking with the scheme's pivot button (Maya: `Alt` + middle click)
  makes the point under the cursor the centre you tumble around.
- **Wheel zooms toward the cursor**: off zooms toward the middle of the view.

## Hotkeys

Every command in the menus can have a key.

- Type in the search box to find a command or a key.
- **Change…** (or Enter) and then press the new key; Esc cancels. **Clear** removes a key,
  **Reset** puts back the default and **Reset All** puts back every default.
- If the key is already used, Cumadh asks whether to move it. Cumadh will not accept the dialog while
  two commands share a key, since then neither would work; the **Status** column shows the
  clash.
- **Export…** saves your keys as a file and **Import…** loads one, for example to take your
  keys from one lab computer to another.

The [Hotkeys](hotkeys.md) page lists every default key. The new window commands are here too:
**Quick Brush Settings** (`Shift+Space`), **Find Command** (`F3`), **Add to or Remove from
Favourites** (`Ctrl+D`) and the commands of the **Windows** menu, so you can give each another key.

## What Cumadh remembers

Without any dialog, Cumadh remembers how you left the window: the layout you chose in **Windows >
Layout** (and the **Custom** layout you saved), where the panels are, which **Properties**
sections are open, and each library's **Favourites** and **Recent** lists. **Windows > Layout >
Reset Layout** puts the panels back to the chosen layout. These are kept in `preferences.ini`
(see below).

## Tablet

On Windows, **Tablet API** chooses how Cumadh reads your pen:

- **Windows Ink** (recommended) works with most pens and tablets.
- **Wintab** is for older Wacom-compatible drivers. Use it only if pen pressure does not work
  with Windows Ink; it needs the tablet maker's driver.

On macOS and Linux, Cumadh uses the system's own tablet support and there is nothing to choose.
**Windows > Tablet Diagnostics** (`Ctrl+Shift+T`) shows the pen's pressure, tilt and event rate
live, which helps to check a tablet. See [Troubleshooting](troubleshooting.md).

## General

**Autosave a recovery copy of unsaved work** (on by default) and **Autosave every** (5 minutes
by default, 1 to 60) control autosave; see
[Saving, exporting and recovery](saving-and-exporting.md).

**Colour theme**: **System** (the default) follows your computer's light or dark setting;
**Light** and **Dark** choose one whatever the system uses. The change shows as soon as you click
**OK**. The 3D viewport keeps its own dark background in every theme, so your model looks the
same.

**Length units**: **Centimetres** (the default), **Millimetres**, **Metres** or **Inches**, for the
lengths Cumadh shows and you type: the near and far clipping planes in the Camera panel, and the
search, occlusion and cavity distances in Extract Texture Maps. One unit of your model is one
centimetre, as in Mudbox and Maya and in the FBX files Cumadh exports; the setting changes only how
lengths are shown, never your model or its files. Brush sizes are in screen pixels, as in Mudbox.

## Where Cumadh keeps your settings

| | Settings folder |
|---|---|
| Windows | `%LOCALAPPDATA%\Cumadh` |
| macOS | `~/Library/Preferences/Cumadh` |
| Linux | `~/.config/Cumadh` |

In it: `preferences.ini` (your choices and recent projects), `hotkeys.json` (your keys),
`navigation/` (extra navigation schemes), and `stamps/`, `stencils/` and `brushes/` (stamps,
stencils and brush presets you added). Deleting the folder while Cumadh is closed puts every
setting back to its default (it does not touch your projects).

## Language

Cumadh's interface is prepared for English and Irish and follows your system's language; the
Irish translation is still being written, so untranslated text shows in English. To choose a
language yourself, start Cumadh with `--language`, for example `cumadh --language ga` (Irish) or
`cumadh --language en` (English). This guide is in English only for now.

Next: [Hotkeys](hotkeys.md)
