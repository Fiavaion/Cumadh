# Troubleshooting

[Back to the guide](index.md)

## "Cumadh could not start Vulkan"

Cumadh draws with Vulkan, which comes with your graphics driver. This message means the driver
is missing, too old, or the computer's graphics chip cannot do Vulkan 1.3.

- Install the latest driver from your graphics card maker (NVIDIA, AMD or Intel), not only the
  one Windows Update offers, then restart the computer.
- On a laptop with two graphics chips, make sure Cumadh may use the more powerful one (Windows
  Settings > System > Display > Graphics).
- On a lab computer, ask your IT team: [Installing on Windows](install-windows.md) lists what
  Cumadh needs.
- On a Mac, Cumadh runs Vulkan through MoltenVK, which comes with it: see
  [Installing on macOS](install-macos.md).

If the viewport shows an error message after Cumadh has started, note what you were doing and
check the log file (below).

## Pen pressure does not work

1. Open **Windows > Tablet Diagnostics** (`Ctrl+Shift+T`) and draw on the tablet. It shows the
   device, pressure and tilt Cumadh receives, and which tablet API is in use.
2. If the pressure stays at the same value, try the other API: **Edit > Preferences > Tablet**,
   **Tablet API**. **Windows Ink** is the default and works with most tablets. **Wintab** suits
   older Wacom-compatible drivers and needs the tablet maker's driver installed; if Wintab
   cannot start, Cumadh says so and keeps using Windows Ink.
3. Check the pressure curve: the **Strength on pressure** and **Size on pressure** curves in
   the **Falloff** section of the **Properties** panel (top right) only act when their boxes are
   ticked.
4. In Wacom's own settings, make sure Windows Ink is turned on for Cumadh if you use Windows Ink.

## The model is slow to sculpt

- Step down a level (`Page Down`) for broad changes; high levels have millions of faces.
- Close other programs that use the graphics card.
- If adding a level is refused, it would not fit in memory: delete the highest level or work
  on part of the model.

## I cannot find a panel or a setting

- Use the **Windows** menu: each panel has a command that shows it and moves the keyboard focus
  to it. Panels can be dragged to another place and float as windows; drag them back by the
  title, or choose **Windows > Layout > Reset Layout** to put every panel back.
- The tool tray along the bottom holds Sculpt Tools, Paint Tools, Stamps, Stencils, Brush
  Presets and Material as tabs; if a tab is missing, a tab bar arrow at its end scrolls to it.
- Every setting of the brush is in the **Properties** panel, top right, in sections. A closed
  section only shows its heading: click it to open it.
- Press **F3** (**Help > Find Command**) and type what you are looking for. It finds menu
  commands, brushes, stamps, stencils, presets and panels, and takes you there.
- The tool line in the status bar names the brush, stamp, stencil and mirror in use. If strokes
  do something you did not expect, read it first: a stamp, a stencil or a mirror may be on.

## Keys do not do what this guide says

Someone may have changed them. **Edit > Preferences > Hotkeys > Reset All** puts every key
back to its default; the [Hotkeys](hotkeys.md) page lists the defaults. The navigation scheme
(Maya, ZBrush or Blender) changes the mouse buttons: see [Preferences](preferences.md).

## Double-clicking a project on a Mac opens Cumadh without the project

This is a known gap on macOS: use **File > Open Project…** instead. On Windows and Linux,
double-clicking a `.cumadh` file opens it.

## Log files

Cumadh writes a log that helps when reporting a problem:

| | Log file |
|---|---|
| Windows | `%LOCALAPPDATA%\Cumadh\logs\cumadh.log` |
| macOS | `~/Library/Application Support/Cumadh/logs/cumadh.log` |
| Linux | `~/.local/share/Cumadh/logs/cumadh.log` |

Attach it when you report a problem, with the steps that led to it.
