# 000_start.md: restart Cré on a new machine

Written 2026-10-09 when the project moved from the home PC to the work desktop.
In a new Claude Code session, say: **"Read 000_start.md and get this project running."**

Claude: work through the sections in order, run the commands yourself, and stop only for
things that need the user (sign-ins, admin prompts, decisions). Then read `CLAUDE.md` and
`docs/STATUS.md` as usual.

## 1. Where things stand

- **Repo:** https://github.com/Fiavaion/Cumadh (private). Everything is pushed. Nothing is
  merged to `main`.
- **Branch stack:** `main` ← `m1` ← `m2` ← `m3` ← `m4` ← `m5`. Stacked PRs: #1→main, #2→m1,
  #3→m2, #4→m3. M0–M4 are done apart from hands-on hardware checks and CI.
- **`m5`** (current, `fec296d` or later) has remesh, Auto UV and decimation merged. Three of
  the four PRD M5 musts pass.
- **`m5-guides`** (`edb4095`) is the unfinished guide-curves slice, the fourth M5 must. It
  is paused, unmerged and untested as a whole.
- **CI (GitHub Actions) is blocked by billing** until the user fixes it.

## 2. Install the toolchain (Windows 11)

Run these from an elevated terminal where the work PC allows it. Where winget or admin
rights are blocked, ask the user to install through IT.

| Tool | Version on the home PC | Install |
|---|---|---|
| Git and GitHub CLI | any recent | `winget install Git.Git GitHub.cli`, then `gh auth login` as **Fiavaion** |
| Visual Studio 2022 Community, "Desktop development with C++" workload | 17.14 | `winget install Microsoft.VisualStudio.2022.Community`, then add the workload in the VS Installer |
| CMake | ≥ 3.28 (4.1.2 used) | comes with VS; or `winget install Kitware.CMake` |
| Python | 3.11 | `winget install Python.Python.3.11` |
| Vulkan SDK | 1.4.357.0 at `C:\VulkanSDK` | `winget install KhronosGroup.VulkanSDK` (**not** `LunarG.VulkanSDK`) |
| LLVM, for clang-format | 23.1.2 | `winget install LLVM.LLVM` (the check expects clang-format 23) |
| vcpkg | any recent | `git clone https://github.com/microsoft/vcpkg D:\vcpkg`, run `D:\vcpkg\bootstrap-vcpkg.bat`, then set a **user** environment variable `VCPKG_ROOT=D:\vcpkg` |
| Docker Desktop | optional | only for local Linux checks while CI is down |

- **GPU:** an NVIDIA RTX-class GPU is strongly recommended. Tests labelled `gpu` need a
  real GPU with a current driver.
- **Different paths:** if the work PC has no `D:` drive or uses other paths, use them and
  update `notes/claude-memory/cre-project-setup.md` to match.

## 3. Clone and build

```powershell
git clone https://github.com/Fiavaion/Cumadh D:\AIprojects\Cumadh
cd D:\AIprojects\Cumadh
git config user.name "Fiavaion"; git config user.email "fiavaion101@gmail.com"
git switch m5
cmake --preset windows-msvc-debug      # first run builds Qt through vcpkg: about 90 minutes
cmake --build --preset windows-msvc-debug
ctest --preset windows-msvc-debug -LE gpu -j 8
ctest --preset windows-msvc-debug -L gpu -j 1
python tools/check_format.py
```

**Expected on `m5`:** 596 of 596 non-GPU tests pass, and 30 or 31 of 31 GPU tests pass.

**Known flakes:**
- `cre_smoke_freeze` and `cre_smoke_freeze_scale2` fail about 1 run in 5 (TD-017). Rerun one alone.
- `cre_smoke_multires` can time out when the machine is loaded. Rerun it alone.

A behind-proxy work network can break vcpkg downloads. If so, ask the user for the proxy
settings (`HTTPS_PROXY`), rather than editing `vcpkg.json`, which is a change boundary.

## 4. Restore Claude's setup

1. **Global config (Rassel):** `~/.claude` is the private repo https://github.com/Fiavaion/Rassel.
   Follow its README, "First-time setup on a new machine", including the per-machine
   `settings.json` and its SessionStart auto-pull hook.
2. **Project memory:** Claude Code keeps memory per machine, under a folder named after the
   project path, and Rassel doesn't sync it. Copy the repo's copy across:
   ```powershell
   $key = (Resolve-Path .).Path -replace '[:\\/]', '-'      # D:\AIprojects\Cumadh → D--AIprojects-Cumadh
   $mem = "$HOME\.claude\projects\$key\memory"
   New-Item -ItemType Directory -Force $mem | Out-Null
   Copy-Item notes\claude-memory\*.md $mem
   ```
   Check the folder name against what Claude Code created under `~/.claude/projects/` after
   the first session in this repo; drive-letter case can differ, as in `d--AIprojects-Cumadh`.

## 5. Standing rules, from the user, for every agent

- **Docker:** never act on all containers (no `docker stop $(docker ps -q)`, no
  `docker system prune`). Only touch containers we create, by explicit name (`--rm --name cre-…`).
- **Processes:** kill only processes we started, by PID.
- **App data:** never write to `%LOCALAPPDATA%\Cre`. Tests use Qt test mode or scratch profiles.
- **Input:** drive the real app with SendInput only when its window is reliably in front and
  no other `cre.exe` is running.
- **Git:** never push or merge to `main` without the user; never force-push. Pushing the
  milestone branches (`m5`, `m5-*`) is approved.
- **Effort ceiling:** Opus 5.5 at medium effort for everything (global CLAUDE.md, 2026-10-04).
- **Verification tiers:** see `CLAUDE.md` "Verification tiers". Don't repeat the full matrix
  on every slice.

## 6. Next work, in order

1. **Finish guide curves.**
   - `git switch m5-guides`; the slice is described in ADR-026 and STATUS.
   - Build once and run the full ctest once, including `cre_smoke_guides`.
   - Regenerate the goldens if they're missing: `python tools/regen_golden.py guides`.
   - Show the user `tests/golden/guides_off.png` and `guides_on.png` side by side. The PRD
     must needs their sign-off.
   - Fix the TD-GUIDES placeholders as the next free TD numbers. Merge into `m5` with
     `--no-ff`, run one full ctest, then push `m5`.
2. **End-of-M5 review.** One fresh-context `verify` pass over `m5` against PRD §M5; fix
   blockers only and send the rest to the TECHNICAL_DEBT.md backlog. Then report M5 to the user.
3. **M6 waits for the user.** Don't start it until they say so.

## 7. Open user decisions (details in `docs/STATUS.md`)

- **Remesh time:** does the 30 s remesh must include the detail reprojection? With it, the
  time is 27–30.5 s.
- **UV stretch:** is "stretch within xatlas defaults" correctly read as ≤ 5 % above stock
  xatlas?
- **Normal-map threshold:** ≥ 99.9 % of interior texels within 1 LSB and max ≤ 4 LSB.
- **Remesh and Auto UV behaviour:** paint is kept rather than transferred after Auto UV;
  sculpt layers are flattened on remesh.
- **Older M1–M4 items:** listed in STATUS.
- **User-side tasks:**
  - fix GitHub billing so CI runs;
  - a Mac smoke test, including `cre --smoke-gpu-paint`;
  - a Wacom pen check;
  - a Mudbox side-by-side;
  - a real head mesh.

Once the work PC builds and passes, this file has served its purpose. Leave it in place
for the next move; the `transfer` skill rewrites it.
