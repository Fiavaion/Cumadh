# Installing Cumadh on Windows

Cumadh ships for Windows as one Windows Installer package, `Cumadh-<version>-x64.msi`. It
installs for every user of the machine into `C:\Program Files\Cumadh`, adds **Cumadh** to the
Start menu, and opens `.cumadh` project files when you double-click them. Cumadh needs no
licence server, no account and no network connection.

Download the installer from Cumadh's releases page,
<https://github.com/Fiavaion/Cumadh/releases>. Version 0.1.0 is a beta.

## System requirements

| | |
|---|---|
| Windows | Windows 11, 64-bit (x64). Windows 10 64-bit is expected to work but is not tested |
| Graphics | A GPU and driver with **Vulkan 1.3**, with a current driver from the GPU maker (NVIDIA, AMD or Intel). To check a machine, see "Checking an install" below. Drivers installed by Windows Update sometimes leave Vulkan out; if Cumadh says it could not start Vulkan, install the maker's driver |
| Disk | about 50 MB for Cumadh, plus space for your projects |
| Rights | Administrator rights to install or uninstall (Cumadh is installed for all users) |

The installer carries everything else Cumadh needs, including the Microsoft Visual C++
runtime, so nothing has to be installed first.

## Installing

Double-click the `.msi`, accept the licence (Apache-2.0), choose a folder or keep the
default, and confirm the administrator prompt.

### Unsigned build: Windows SmartScreen

Current Cumadh installers are **not code-signed** yet. When you open one you downloaded,
Windows SmartScreen may say "Windows protected your PC". Choose **More info**, check
that the file is the one you expected, then **Run anyway**. Explorer's file Properties
may also offer an **Unblock** check box for a downloaded file. Signing the installer is
planned as a release step before 1.0; after that this warning goes away.

Managed fleets that only allow signed software need an allow rule (for example by the
file's hash) until signed builds exist.

## Silent installation for lab IT (SCCM, Intune, scripts)

Run from an elevated command prompt or your deployment tool's system context:

```bat
msiexec /i Cumadh-0.1.0-x64.msi /qn /norestart /l*v "%TEMP%\cumadh-install.log"
```

- `/qn` shows no interface at all; `/qb` shows only a progress bar.
- `/l*v <file>` writes a full log; keep it when reporting an install problem.
- The package is per-machine (`ALLUSERS=1` is built in); there are no per-user options.
- Exit code `0` means success and `3010` success with a restart pending (Cumadh itself never
  asks for one). Any other code is a Windows Installer error; the log says which.

Properties you can set on the command line:

| Property | Default | Meaning |
|---|---|---|
| `INSTALLFOLDER` | `C:\Program Files\Cumadh` | Where Cumadh is installed, e.g. `INSTALLFOLDER="D:\Apps\Cumadh"` |

For detection rules, use the MSI product code that your tool reads from the package, or
the presence of `C:\Program Files\Cumadh\cumadh.exe` with its file version, which matches the
installer's version (`0.1.0.0` for `Cumadh-0.1.0-x64.msi`). Every Cumadh installer
shares one **UpgradeCode**, `{B7BF5701-D4A3-41E7-8546-A462D09FA81E}`, which never
changes.

### Upgrading

Install the new `.msi` the same way. It replaces the installed version in one step: the
installer first removes the old version, then installs the new one. There is no need to
uninstall first. Installing an *older* version over a newer one is refused. Users' settings,
hotkeys, brush presets and logs are not touched by an upgrade (see below).

### Uninstalling

```bat
msiexec /x Cumadh-0.1.0-x64.msi /qn /norestart /l*v "%TEMP%\cumadh-uninstall.log"
```

or by product code: `msiexec /x {product-code} /qn`. Settings > Apps > Installed apps
(or Control Panel > Programs) works for interactive uninstalls. Uninstalling removes the
program folder, the Start-menu shortcut and the `.cumadh` file type.

## Where Cumadh keeps your data

The program folder is never written to. Each user's preferences, hotkeys, brush presets
and logs live in `%LOCALAPPDATA%\Cumadh` (logs in `%LOCALAPPDATA%\Cumadh\logs\cumadh.log`), and
projects wherever the user saves them (Documents by default). Two more folders there can
grow:

- `%LOCALAPPDATA%\Cumadh\autosave\` holds the recovery copies of unsaved work: up to 3 per
  open scene, each about the size of the saved project (about 76 MB for a model of 6 million
  vertices). Saving the project or quitting Cumadh normally deletes them. After a crash they
  stay until the user recovers or discards them at the next start; a copy older than its
  saved project is deleted automatically once it is 30 days old.
- `%LOCALAPPDATA%\Cumadh\crashes\` holds a crash report (a minidump) for each crash, useful
  for bug reports; only the newest 10 are kept.

To clear them, for example in a log-off script, delete those two folders while Cumadh is not
running; deleting `autosave` throws away any work a crash left unsaved. Uninstalling leaves
all of this in place; delete `%LOCALAPPDATA%\Cumadh` to reset a user completely.

## Checking an install (for IT and developers)

`tools/msi_smoke.ps1` in the source repository installs a package silently, runs the
installed Cumadh's built-in self-tests (Vulkan start-up, mesh import and sculpting, pen
input, project save and reopen, and a student's whole path: import a mesh, subdivide,
sculpt, save, quit, then reopen the saved project in a second run and compare it) and
uninstalls it again, checking each step. It needs an elevated PowerShell on a machine with
a Vulkan GPU and Cumadh not yet installed:

```powershell
powershell -ExecutionPolicy Bypass -File tools\msi_smoke.ps1 -Msi Cumadh-0.1.0-x64.msi -Mesh C:\path\to\any.obj
```

To check that a machine's GPU and driver can run Cumadh without the test script, run
`"C:\Program Files\Cumadh\cumadh.exe" --smoke` from a command prompt: exit code 0 means Cumadh
started Vulkan and drew its viewport. Its self-tests use a separate scratch profile, so
they leave the user's settings alone.

### Fresh-image smoke test (lab IT)

The check that matters for a lab is on a machine like the students' own: a fresh
Windows 11 image with no developer tools. A developer makes a self-contained kit
folder from a checkout:

```powershell
python tools\package_windows.py
powershell -ExecutionPolicy Bypass -File packaging\windows\sandbox\prepare_kit.ps1 -Out C:\CumadhKit
```

The kit holds the MSI, `msi_smoke.ps1`, a test mesh, `run_fresh_image_smoke.ps1` and
`cumadh_fresh_image.wsb`. Then either:

- **On a lab machine** (the real test: it has the lab's GPU and driver): copy the folder
  over, and from an elevated PowerShell run
  `powershell -ExecutionPolicy Bypass -File C:\CumadhKit\run_fresh_image_smoke.ps1`.
- **In Windows Sandbox** (a throwaway clean Windows 11 on any Pro or Enterprise machine;
  it needs the optional feature "Windows Sandbox", which takes a restart to turn on):
  double-click `C:\CumadhKit\cumadh_fresh_image.wsb`. The sandbox starts with networking off,
  runs the script at logon and writes the result back into the kit folder. Close the
  sandbox window when `logs\result.txt` appears; everything in it is discarded.

The first line of `logs\result.txt` is the verdict, followed by the machine, its GPU and
anything that failed; every installer and self-test log is beside it:

| Verdict | Meaning |
|---|---|
| `PASS` | Installs, starts Vulkan, imports, sculpts, saves, reopens and uninstalls cleanly |
| `NO-VULKAN` | Installs and uninstalls cleanly and Cumadh starts (so no file is missing from the package), but the machine has no usable Vulkan 1.3. Expected in Windows Sandbox, whose shared GPU offers DirectX only; on a lab machine, install the GPU maker's driver |
| `FAIL` | Anything else; the lines below it say what. An exit code of `-1073741515` means Windows could not find a DLL that Cumadh needs: please report it with the logs |

## Building the installer

Developers build the package with `python tools/package_windows.py` (it needs Cumadh's
Windows build environment, Visual Studio 2022 with CMake and vcpkg, and the WiX Toolset 5
.NET tool: `dotnet tool install --global wix --version 5.0.2`); the result is
`dist/Cumadh-<version>-x64.msi`.
