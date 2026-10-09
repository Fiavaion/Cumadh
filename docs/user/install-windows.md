# Installing Cré on Windows

Cré ships for Windows as one Windows Installer package, `Cre-<version>-x64.msi`. It
installs for every user of the machine into `C:\Program Files\Cre`, adds **Cré** to the
Start menu, and opens `.cre` project files when you double-click them. Cré needs no
licence server, no account and no network connection.

## System requirements

| | |
|---|---|
| Windows | Windows 11, 64-bit (x64). Windows 10 64-bit is expected to work but is not tested |
| Graphics | A GPU and driver with **Vulkan 1.3**, with a current driver from the GPU maker (NVIDIA, AMD or Intel). To check a machine, see "Checking an install" below. Drivers installed by Windows Update sometimes leave Vulkan out; if Cré says it could not start Vulkan, install the maker's driver |
| Disk | about 50 MB for Cré, plus space for your projects |
| Rights | Administrator rights to install or uninstall (Cré is installed for all users) |

The installer carries everything else Cré needs, including the Microsoft Visual C++
runtime, so nothing has to be installed first.

## Installing

Double-click the `.msi`, accept the licence (Apache-2.0), choose a folder or keep the
default, and confirm the administrator prompt.

### Unsigned build: Windows SmartScreen

Current Cré installers are **not code-signed** yet. When you open one you downloaded,
Windows SmartScreen may say "Windows protected your PC". Choose **More info**, check
that the file is the one you expected, then **Run anyway**. Explorer's file Properties
may also offer an **Unblock** check box for a downloaded file. Signing the installer is
planned as a release step before 1.0; after that this warning goes away.

Managed fleets that only allow signed software need an allow rule (for example by the
file's hash) until signed builds exist.

## Silent installation for lab IT (SCCM, Intune, scripts)

Run from an elevated command prompt or your deployment tool's system context:

```bat
msiexec /i Cre-0.0.1-x64.msi /qn /norestart /l*v "%TEMP%\cre-install.log"
```

- `/qn` shows no interface at all; `/qb` shows only a progress bar.
- `/l*v <file>` writes a full log; keep it when reporting an install problem.
- The package is per-machine (`ALLUSERS=1` is built in); there are no per-user options.
- Exit code `0` means success and `3010` success with a restart pending (Cré itself never
  asks for one). Any other code is a Windows Installer error; the log says which.

Properties you can set on the command line:

| Property | Default | Meaning |
|---|---|---|
| `INSTALLFOLDER` | `C:\Program Files\Cre` | Where Cré is installed, e.g. `INSTALLFOLDER="D:\Apps\Cre"` |

For detection rules, use the MSI product code that your tool reads from the package, or
the presence of `C:\Program Files\Cre\cre.exe` with its file version. Every Cré installer
shares one **UpgradeCode**, `{B7BF5701-D4A3-41E7-8546-A462D09FA81E}`, which never
changes.

### Upgrading

Install the new `.msi` the same way. It replaces the installed version in one step
(the old version is removed after the new one is in place); there is no need to uninstall
first. Installing an *older* version over a newer one is refused. Users' settings,
hotkeys, brush presets and logs are not touched by an upgrade (see below).

### Uninstalling

```bat
msiexec /x Cre-0.0.1-x64.msi /qn /norestart /l*v "%TEMP%\cre-uninstall.log"
```

or by product code: `msiexec /x {product-code} /qn`. Settings > Apps > Installed apps
(or Control Panel > Programs) works for interactive uninstalls. Uninstalling removes the
program folder, the Start-menu shortcut and the `.cre` file type.

## Where Cré keeps your data

The program folder is never written to. Each user's preferences, hotkeys, brush presets
and logs live in `%LOCALAPPDATA%\Cre` (logs in `%LOCALAPPDATA%\Cre\logs\cre.log`), and
projects wherever the user saves them (Documents by default). Uninstalling leaves these
in place; delete `%LOCALAPPDATA%\Cre` to reset a user's settings.

## Checking an install (for IT and developers)

`tools/msi_smoke.ps1` in the source repository installs a package silently, runs the
installed Cré's built-in self-tests (Vulkan start-up, mesh import and sculpting, pen
input, project save and reopen) and uninstalls it again, checking each step. It needs an
elevated PowerShell on a machine with a Vulkan GPU and Cré not yet installed:

```powershell
powershell -ExecutionPolicy Bypass -File tools\msi_smoke.ps1 -Msi Cre-0.0.1-x64.msi -Mesh C:\path\to\any.obj
```

To check that a machine's GPU and driver can run Cré without the test script, run
`"C:\Program Files\Cre\cre.exe" --smoke` from a command prompt: exit code 0 means Cré
started Vulkan and drew its viewport. Its self-tests use a separate scratch profile, so
they leave the user's settings alone.

## Building the installer

Developers build the package with `python tools/package_windows.py` (it needs the
build environment in `CLAUDE.md` and the WiX Toolset 5 .NET tool:
`dotnet tool install --global wix --version 5.0.2`); the result is
`dist/Cre-<version>-x64.msi`. Packaging decisions are recorded in
`docs/ARCHITECTURE.md` ADR-027.
