# Installing Cumadh on macOS

> **Not available yet.** Cumadh 0.1.0 is for Windows only; macOS and Linux versions are
> planned. The current code does not yet build on macOS (2026-12-09), so this page describes
> the planned package.

Cumadh ships for macOS as two disk images, one per kind of Mac:

| Disk image | For |
|---|---|
| `Cumadh-<version>-macos-arm64.dmg` | Macs with Apple silicon (M1 and later) |
| `Cumadh-<version>-macos-x86_64.dmg` | Macs with an Intel processor |

To see which you have, choose Apple menu > **About This Mac**: "Chip Apple M…" means Apple
silicon, "Processor … Intel" means Intel. Both images are signed with a Developer ID and
notarised by Apple. Cumadh needs no licence server, no account and no network connection.

> **Status (2026-10-09):** the packaging scripts exist but no DMG has been built yet: there
> is no Mac on the development desk and CI is paused. The first build on a Mac checks
> everything below.

## System requirements

| | |
|---|---|
| macOS | macOS 14 Sonoma or later |
| Mac | Apple silicon, or an Intel Mac that runs macOS 14 |
| Graphics | Any GPU those Macs have. Cumadh draws through Vulkan, which macOS does not include, so Cumadh carries its own (the Khronos Vulkan loader and MoltenVK, which runs Vulkan on Apple's Metal): nothing to install |

On macOS, Remesh runs on one processor core, so it takes about
twice as long as on the same machine under Windows or Linux.

## Installing

Open the `.dmg`, drag **Cumadh** onto the **Applications** folder beside it, then eject the
disk image. The first time Cumadh is opened, macOS says it was downloaded from the internet and
asks whether to open it: choose **Open**. The notarisation ticket is stapled to the disk
image, so this check works offline too.

Finder and Launchpad list the app as **Cumadh** (its folder is `Cumadh.app`, an ASCII name that is
safe in every script); its menu bar and windows say **Cumadh**. Double-clicking a `.cumadh` project
in Finder starts Cumadh; opening the project itself that way is not wired up yet (use
File > Open Project).

## Deploying to a lab (Jamf, Munki, scripts)

The app is self-contained: copy it into `/Applications` and it runs for every user.

```sh
hdiutil attach -nobrowse -readonly -mountpoint /tmp/cumadh-dmg Cumadh-0.1.0-macos-arm64.dmg
sudo ditto /tmp/cumadh-dmg/Cumadh.app /Applications/Cumadh.app
hdiutil detach /tmp/cumadh-dmg
```

- Detection: `/Applications/Cumadh.app`, bundle identifier `com.fiavaion.cumadh`, version in
  `CFBundleShortVersionString` (`defaults read /Applications/Cumadh.app/Contents/Info.plist CFBundleShortVersionString`).
- Upgrading: replace `Cumadh.app` with the new one (quit Cumadh first).
- Uninstalling: delete `/Applications/Cumadh.app`.
- Mixed fleets: deploy the arm64 image to Apple silicon and the x86_64 image to Intel. The
  Intel build also runs on Apple silicon through Rosetta 2, more slowly.

## Where Cumadh keeps your data

The app is never written to. Each user's preferences, hotkeys and brush presets live in
`~/Library/Preferences/Cumadh`, logs in `~/Library/Application Support/Cumadh/logs/cumadh.log`, and
projects wherever the user saves them. Deleting the app leaves these in place; delete both
folders to reset a user's settings.

## Checking an install

From Terminal, `/Applications/Cumadh.app/Contents/MacOS/cumadh --smoke` starts Cumadh's Vulkan
self-test: exit code 0 means Vulkan started (through the bundled MoltenVK) and the viewport
drew. It uses a separate scratch profile, so it leaves the user's settings alone.

## Building and notarising a release (maintainers)

`tools/package_macos.sh` builds one DMG per run, for one architecture. It needs a Mac, an
Apple Developer Program membership and about half a day the first time (vcpkg builds Qt from
source for each architecture; later runs reuse vcpkg's binary cache).

### What you need once

1. **Tools:** Xcode or its command line tools (`xcode-select --install`), CMake 3.28 or later,
   Ninja, a vcpkg checkout with `VCPKG_ROOT` set to it, and Homebrew's `molten-vk` (Qt's
   build needs its header: `brew install ninja molten-vk autoconf autoconf-archive automake libtool`).
2. **The Vulkan libraries to ship.** Preferred: the LunarG Vulkan SDK for macOS
   (https://vulkan.lunarg.com), with `VULKAN_SDK` pointing at its `macOS` folder: its
   `libvulkan` and `libMoltenVK` are universal and built for old macOS versions, so they serve
   both DMGs. The alternative, `brew install vulkan-loader molten-vk`, gives Apple-silicon-only
   libraries built for your own macOS version, which the script refuses if that is later than
   macOS 14. To use another copy, configure with `-DCUMADH_MACOS_VULKAN_LIBRARY_DIR=<folder>`.
3. **A Developer ID Application certificate** in your login keychain (Xcode > Settings >
   Accounts > Manage Certificates > +, or developer.apple.com > Certificates). Its name is what
   `security find-identity -v -p codesigning` prints, for example
   `Developer ID Application: Your Name (TEAMID)`.
4. **A notarytool keychain profile**, so the script never sees your credentials. Make an
   app-specific password at account.apple.com, then:

   ```sh
   xcrun notarytool store-credentials cumadh-notary --apple-id you@example.com --team-id TEAMID
   ```

   (it asks for the app-specific password and keeps it in the keychain).
5. **For the Intel DMG on an Apple silicon Mac:** Rosetta 2 (`softwareupdate --install-rosetta`).

### Each release

```sh
export VCPKG_ROOT=~/vcpkg VULKAN_SDK=~/VulkanSDK/<version>/macOS
ID="Developer ID Application: Your Name (TEAMID)"
tools/package_macos.sh --arch arm64  --identity "$ID" --notary-profile cumadh-notary
tools/package_macos.sh --arch x86_64 --identity "$ID" --notary-profile cumadh-notary
```

Each run builds `cumadh` in `build/macos-<arch>-package` with the release-only packaging triplet,
assembles `Cumadh.app` with `cmake --install` (checking that every file is there and that every
library holds the right architecture and needs nothing newer than macOS 14), signs every
library and plugin and then the app with your Developer ID under the hardened runtime
(`packaging/macos/cumadh.entitlements`, which asks for no exceptions), makes
`dist/Cumadh-<version>-macos-<arch>.dmg`, signs it, submits it to Apple's notary service and
waits (usually minutes), staples the ticket, and verifies the result with Gatekeeper
(`spctl`) and by running `cumadh --smoke` from the mounted image. If Apple rejects it, the
notary log is saved as `build/macos-<arch>-package/package/notarytool-log.json`.

Useful options: `--dry-run` prints every command without running any; `--ad-hoc` makes an
ad-hoc signed test build for your own Mac (no certificate, no notarisation);
`--skip-build` repackages the existing build; `--no-smoke` skips the self-test (for example
over SSH, with no desktop session).

Then test each DMG as a student would: copy it to a Mac that has never had Cumadh (one Apple
silicon, one Intel for the Intel image), open it from Finder, install, launch, import a mesh,
sculpt, save and reopen. Notarisation must pass, and the app must launch on both Apple
silicon and Intel.
