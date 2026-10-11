# Installing Cré on Linux

Cré ships for Linux as one AppImage, `Cre-<version>-x86_64.AppImage`: a single file that
runs on most 64-bit (x86_64) distributions without being installed and without
administrator rights. Cré needs no licence server, no account and no network connection.

> **Status (2026-10-10):** an AppImage has been built (Ubuntu 24.04 container, prebuilt Qt
> 6.11.2) and passes its own `--smoke` and `--smoke-render` under a virtual X server with
> Mesa's CPU Vulkan driver. It has not yet been run on a Linux desktop with a GPU or on a
> second distribution.

## System requirements

| | |
|---|---|
| Processor | 64-bit x86 (x86_64) |
| Distribution | One whose C library (glibc) is at least as new as that of the machine the AppImage was built on. The release notes name it; an AppImage built on Ubuntu 24.04 needs glibc 2.39 or later (Ubuntu 24.04, Fedora 40, Debian 13 and later) |
| Desktop | An X11 session, or Wayland with XWayland (the default on GNOME and KDE Plasma): Cré uses Qt's X11 back end |
| Graphics | A GPU and driver with **Vulkan 1.3**, and the distribution's Vulkan loader (below) |
| Libraries | The system's OpenGL dispatch libraries (libglvnd: `libOpenGL.so.0`, `libGL.so.1`, `libEGL.so.1`), X11/xcb, fontconfig and freetype, which desktops install; the one minimal installs often lack is `libOpenGL.so.0` (below) |

The AppImage carries Qt and Cré's other libraries. It deliberately does not carry the
Vulkan loader: the system's loader is the one that finds the GPU driver's Vulkan support, so
it must come from the distribution:

| Distribution | Vulkan loader and drivers |
|---|---|
| Ubuntu, Debian, Mint | `sudo apt install libvulkan1 mesa-vulkan-drivers` (AMD and Intel; NVIDIA's own driver includes Vulkan) |
| Fedora | `sudo dnf install vulkan-loader mesa-vulkan-drivers` |
| Arch, Manjaro | `sudo pacman -S vulkan-icd-loader` plus `vulkan-radeon`, `vulkan-intel` or `nvidia-utils` |

`vulkaninfo --summary` (package `vulkan-tools`) shows whether a machine has a Vulkan 1.3 GPU.

The AppImage carries Qt but takes OpenGL's dispatch libraries from the system (Qt loads them
even though Cré draws with Vulkan). If Cré does not start and says `libOpenGL.so.0` cannot be
found:

| Distribution | OpenGL dispatch libraries |
|---|---|
| Ubuntu, Debian, Mint | `sudo apt install libopengl0 libgl1 libegl1` |
| Fedora | `sudo dnf install libglvnd-opengl libglvnd-glx libglvnd-egl` |
| Arch, Manjaro | `sudo pacman -S libglvnd` |

## Running

```sh
chmod +x Cre-0.0.1-x86_64.AppImage
./Cre-0.0.1-x86_64.AppImage                 # start Cré
./Cre-0.0.1-x86_64.AppImage scan.obj        # import a mesh
./Cre-0.0.1-x86_64.AppImage project.cre     # open a project
```

If it does not start and the message mentions FUSE, either install FUSE 2 (Ubuntu 24.04:
`sudo apt install libfuse2t64`; older Ubuntu and Debian: `libfuse2`) or run it with
`--appimage-extract-and-run` as the first argument.

## Adding Cré to the application menu

An AppImage does not add itself to the menu. Tools such as Gear Lever or AppImageLauncher do
it for you; by hand, for one user (the AppImage carries the menu entry, the icon and the
`.cre` file type):

```sh
mkdir -p ~/Applications && mv Cre-0.0.1-x86_64.AppImage ~/Applications/
APP=~/Applications/Cre-0.0.1-x86_64.AppImage
cd "$(mktemp -d)" && "$APP" --appimage-extract >/dev/null
mkdir -p ~/.local/share/applications ~/.local/share/icons/hicolor/256x256/apps ~/.local/share/mime/packages
sed "s|^Exec=cre|Exec=$APP|" squashfs-root/usr/share/applications/cre.desktop > ~/.local/share/applications/cre.desktop
cp squashfs-root/usr/share/icons/hicolor/256x256/apps/cre.png ~/.local/share/icons/hicolor/256x256/apps/
cp squashfs-root/usr/share/mime/packages/cre.xml ~/.local/share/mime/packages/
update-mime-database ~/.local/share/mime && update-desktop-database ~/.local/share/applications
```

For every user of a lab machine, put the AppImage in `/opt/cre/` and the same three files
under `/usr/local/share` (with `Exec=/opt/cre/Cre-0.0.1-x86_64.AppImage %f`), then run the
two update commands on those folders with `sudo`. Upgrading is replacing the file;
uninstalling is deleting it (and those three files).

## Where Cré keeps your data

The AppImage is never written to. Each user's preferences, hotkeys and brush presets live in
`~/.config/Cre`, logs in `~/.local/share/Cre/logs/cre.log`, and projects wherever the user
saves them. Delete both folders to reset a user's settings.

## Checking an install

`./Cre-0.0.1-x86_64.AppImage --smoke` starts Cré's Vulkan self-test: exit code 0 means Vulkan
started and the viewport drew. It uses a separate scratch profile, so it leaves the user's
settings alone.

## Building the AppImage (maintainers)

`tools/package_linux.sh` builds the release, lays out an AppDir with `cmake --install`
(`cmake/CreInstallLinux.cmake`), and runs linuxdeploy, which copies in the libraries that
Cré and Qt's X11 plugin need (except those every distribution provides, and the Vulkan
loader), and writes the AppImage with its bundled AppImage plugin. It then checks that every
program and library in the AppDir finds its libraries without the build machine's folders.

1. Build on the **oldest** distribution the AppImage should run on (glibc only ever works
   forwards): the linux-gcc presets' tools (GCC, CMake 3.28 or later, Ninja, `VCPKG_ROOT`),
   the system packages vcpkg's Qt needs to build (its X11/xcb, OpenGL and fontconfig
   development files; vcpkg names any that are missing), and `file`.

   Building Qt through vcpkg takes hours. A prebuilt Qt 6.7 or later for `gcc_64` (the
   official installer, or `aqt install-qt linux desktop 6.11.2 linux_gcc_64`) does instead,
   as CI does: set `CRE_QT_PREFIX` (or pass `--qt-prefix`) to its folder, for example
   `export CRE_QT_PREFIX=~/Qt/6.11.2/gcc_64`. The script then configures with vcpkg's `qt`
   feature off and that Qt on `CMAKE_PREFIX_PATH`, and gives linuxdeploy its `lib` folder.
   Its X11 plugin needs the xcb runtime packages on the build machine too (Ubuntu:
   `libxcb-cursor0 libxkbcommon-x11-0 libxcb-icccm4 libxcb-image0 libxcb-keysyms1
   libxcb-randr0 libxcb-render-util0 libxcb-shape0 libxcb-xinerama0 libopengl0`).
2. Get linuxdeploy (MIT licence), and record its SHA-256 with the release, as the
   continuous build changes:

   ```sh
   curl -LO https://github.com/linuxdeploy/linuxdeploy/releases/download/continuous/linuxdeploy-x86_64.AppImage
   sha256sum linuxdeploy-x86_64.AppImage
   chmod +x linuxdeploy-x86_64.AppImage
   ```

3. Package, and run the result's self-test (it needs a display and a Vulkan driver; on a
   headless machine use Mesa's CPU driver under a virtual X server, as CI does:
   `xvfb-run -a -s "-screen 0 1280x1024x24" dist/Cre-<version>-x86_64.AppImage --smoke`):

   ```sh
   tools/package_linux.sh --linuxdeploy ./linuxdeploy-x86_64.AppImage --smoke
   CRE_QT_PREFIX=~/Qt/6.11.2/gcc_64 tools/package_linux.sh --linuxdeploy ./linuxdeploy-x86_64.AppImage
   ```

   The result is `dist/Cre-<version>-x86_64.AppImage`. In a container without FUSE, set
   `APPIMAGE_EXTRACT_AND_RUN=1` so linuxdeploy (itself an AppImage) can run. `--dry-run`
   prints the commands; `--skip-build` repackages the existing build.

Qt's plugins are installed by CMake and their libraries deployed with linuxdeploy's
`--deploy-deps-only`, not by linuxdeploy-plugin-qt, which needs the shipped Qt's `qmake` and
picks plugins by its own rules: the AppImage carries exactly the plugin Cré's tests run with.
