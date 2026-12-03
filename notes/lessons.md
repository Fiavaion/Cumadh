# Lessons Ledger — Cumadh

Tag insights inline in code/commits as `LESSON-{ARCH|BUG|PERF|API|UI|TEST|BUILD}-NNN`
where they occur, and consolidate them here via `/lessons`. Capture as they happen, not
retrospectively.

## Log

- **LESSON-BUILD-001:** vcpkg-built Qt cannot build in CI on 2-vCPU private runners
  (qtbase takes ≈ 64 min on 16 threads locally, far longer on 2 vCPUs). Use prebuilt
  official Qt in CI instead of building it from vcpkg there.
- **LESSON-BUG-001:** libc++ has no floating-point `std::from_chars` and its
  `istream`-based parsing path rejects subnormals via `ERANGE`. Use `fast_float` for
  bit-exact float parsing everywhere (OBJ import/export and elsewhere), not
  `std::from_chars` or `istream`.
- **LESSON-BUG-002 (obsolete since ADR-006, the workaround is removed):** Qt 6.10/6.11 `QVulkanWindow` signals one render-finished semaphore
  per frame in flight, not per swapchain image, so recent validation layers report
  `VUID-vkQueueSubmit-pSignalSemaphores-00067` intermittently. It is Qt's code, not
  ours: `app/vulkan_validation.cpp` logs it as a warning and does not count it.
- **LESSON-BUG-003:** with `glslc --target-env=vulkan1.3`, GLSL `discard` compiles to
  `OpDemoteToHelperInvocation`, which needs the `shaderDemoteToHelperInvocation` device
  feature (validation error otherwise). Write alpha 0 with blending instead, or enable it.
- **LESSON-BUILD-003:** vcpkg `qttools[linguist]` depends on `qttools[designer]`, which
  needs `qtbase[network,png]`: adding it changes qtbase's ABI hash and rebuilds all of Qt
  (about an hour locally). The vcpkg root lock also blocks every other vcpkg run on the
  machine meanwhile. The official prebuilt Qt (aqt default install) already ships
  `lupdate`/`lrelease`.
- **LESSON-TEST-001:** to screenshot a Vulkan window on Windows use `PrintWindow(hwnd,
  hdc, PW_RENDERFULLCONTENT)`; `CopyFromScreen` captures whatever window is on top when
  the foreground switch is refused.
- **LESSON-BUILD-002:** the official prebuilt macOS Qt lacks Vulkan (`QT_FEATURE_vulkan -1`,
  no `QVulkanWindow`); build qtbase[vulkan] via vcpkg on macOS CI (release-only triplet,
  kept in the vcpkg binary cache).
- **LESSON-UI-001:** a `QWindow` embedded with `QWidget::createWindowContainer` (the
  Vulkan viewport) ends Qt's Tab chain: keyboard users are trapped in it. Filter Tab /
  Shift+Tab on the window and move focus along the container's focus chain yourself.
- **LESSON-UI-002:** single-key window shortcuts (Space, A, F, 1..9) are tried before the
  focused widget sees the key, so a focused button in a dock can no longer be pressed
  with Space. Accept `ShortcutOverride` for unmodified keys on panel controls
  (`app/widget_keys.h`).
- **LESSON-UI-003:** `QAbstractItemView` emits `activated` on Enter and then *ignores*
  the key, so inside a `QDialog` Enter also presses the default button (OK). Consume
  Enter on the view with an event filter.
- **LESSON-TEST-002:** QtGui exports `qt_handleMouseEvent` / `qt_handleKeyEvent` (what
  Qt Test uses); declaring them gives synthetic input through the real shortcut map
  without linking Qt Test. A shortcut only fires if a window of the app is active.
- **LESSON-TEST-003:** driving the app with `SendInput` from PowerShell: call
  `SetProcessDPIAware()` first (else window rects and screenshots are DPI-virtualised
  and cropped), use `SwitchToThisWindow` when `SetForegroundWindow` is refused, and
  match dialog titles with a wildcard (Qt appends " - Cumadh" on Windows).
- **LESSON-BUILD-004:** MSVC `/W4` passes code that gcc `-Wshadow` and clang
  `-Wunused-variable` reject (an enumerator named like a namespace-scope alias; an unused
  local of a class type). Before pushing core code, run
  `g++ -std=c++20 -fsyntax-only -Wall -Wextra -Wpedantic -Wshadow -Werror -Isrc -Itests
  -isystem vcpkg_installed/x64-windows/include <file>` with the local Strawberry gcc; for
  `src/app` add `-isystem .../include/Qt6{,/QtCore,/QtGui,/QtWidgets}`. gcc 13 also
  flags `const T& r = f(x, makeTemporary())` (`-Wdangling-reference`): name the argument.
- **LESSON-API-001:** Qt 6.11's windows platform plugin rejects the Qt 5 option
  `-platform windows:nowmpointer` ("Unknown option", visible only with
  `QT_FORCE_STDERR_LOGGING=1` because it is printed before any message handler exists).
  Switch pens to Wintab at run time with the private native interface
  `QNativeInterface::Private::QWindowsApplication::setWinTabEnabled(true)`; it returns
  false and keeps Windows Ink when `wintab32.dll` is missing (`platform/tablet_api_windows.cpp`).
- **LESSON-TEST-004:** there is no exported `qt_handleTabletEvent`; inject pens with
  `QWindowSystemInterface::handleTabletEvent` (Qt6::GuiPrivate) and then
  `flushWindowSystemEvents()`. Unlike `qt_handleMouseEvent` it takes *native* pixels:
  convert with `QHighDpi::toNativeLocalPosition` / `toNativeGlobalPosition`, or at 150 %
  scaling every position arrives divided by 1.5.
- **LESSON-BUILD-005:** `slots` is a Qt macro (empty), so a member or parameter named
  `slots` in a Qt-free header breaks, or silently loses its name, once a Qt header is
  included first; mingw's `near` macro does the same to a lambda called `near`.
- **LESSON-BUILD-006:** in the agents' Bash tool, heredoc text (even `<<'EOF'`) loses
  one level of backslashes: a doubled backslash arrives single, and a Python string
  then turns `\a` into BEL and `\n` into a newline. Write files containing backslashes
  with the Write or Edit tool, not through a heredoc.
- **LESSON-PERF-001:** 20 M triangles in one indexed draw (32-bit indices, separate
  position/normal streams, nothing uploaded per frame) take about 3 ms of GPU time on an
  RTX 3080 Laptop at 1503x1119 with 4x MSAA. QVulkanWindow always presents FIFO, so
  uncapped numbers need frames rendered into an unpresented image, and GPU timestamps
  per frame slot; CPU intervals between `startNextFrame` calls average to the display
  rate but their p50/p95 jitter with Qt's frame queueing.
- **LESSON-UI-004:** a keyboard-focusable read-only `QLabel`
  (`Qt::TextSelectableByKeyboard`) shows only a text caret when focused; give it a
  `QLabel:focus { border-color: palette(highlight); }` frame (with a transparent border
  otherwise) so focus is visible.
- **LESSON-BUG-004:** `snprintf("%g")` and `strtod` follow the C locale, which Qt sets to
  the user's: under de-DE the JSON writer wrote `0,5`. Write numbers with `std::to_chars`
  (shortest round-trip for `double`; fine on MSVC, libstdc++ 11+ and Apple libc++ at the
  macOS 14 deployment target) and read them with `fast_float`.
- **LESSON-TEST-005:** a limit test must fail only because of the limit. `[` x 200 fails
  as unterminated input whether or not the nesting cap exists; use balanced input and
  assert the specific message. Prove each new test by reverting the fix (the M1 review
  follow-ups did this for every item).
- **LESSON-BUILD-007:** restoring sources from a tar (or anything that keeps the old
  mtimes) after an experiment leaves MSBuild's objects "up to date" with the experiment:
  `touch` the restored files before rebuilding, or the tests run stale binaries.
- **LESSON-UI-005:** `QLabel::setTextInteractionFlags(Qt::TextSelectableByKeyboard)`
  gives the label `ClickFocus`, not a Tab stop. Keyboard-readable labels need
  `StrongFocus` and a focus frame: use `makeKeyboardReadable()` (`app/widget_keys.h`).
- **LESSON-UI-006:** the Windows 11 style marks a selected table row with a fill of
  `#f5f5f5` on white (1.09:1, the same as its hover fill) plus a 2 px accent bar per cell
  (6.0:1). The bar is the only cue above 3:1; `cumadh --smoke-nav` measures both.
- **LESSON-PERF-002:** a debug MSVC build overflowed its 1 MiB stack parsing about 200
  nested JSON arrays (the recursive parser's frames are large there). Keep
  `json::kMaxDepth` small (64) rather than raising it.
- **LESSON-ARCH-001:** a render thread on a plain `QWindow` (ADR-006) must not rely on
  Qt resize events alone: a window moved to a monitor with another scale factor changes
  size in pixels while its size in points (and so `resizeEvent`) stays the same. Compare
  the surface's `currentExtent` with the swapchain before every frame, and ask for
  another frame after an out-of-date present.
- **LESSON-TEST-006:** to run the real app without touching `%LOCALAPPDATA%\Cumadh`, start
  it with `LOCALAPPDATA`, `APPDATA` and `USERPROFILE` pointing at a scratch folder: Qt's
  `QStandardPaths` on Windows follows them (checked with `qtpaths6 --writable-path`).
- **LESSON-TEST-007:** this machine has two monitors (laptop panel at 150 %, 165 Hz;
  external 1920x1080 at 100 %, ~60 Hz) and a new window opens on either. The benchmark's
  viewport is then 1503x1119 or 1002x746 and vsync-capped fps 163 or ~65, for old and
  new code alike. Compare runs only at the same `viewport.width`, interleave A/B runs,
  and expect noise while other work (WSL, a long python job, another agent's ctest) runs.
- **LESSON-PERF-003:** a render-thread job is not interruptible: closing the window while
  the initial upload runs waits for it (8.9 s for 5 M triangles in a debug build, well
  under 1 s in release). M2's upload jobs should be chunked so a stop request lands
  between chunks.

- **LESSON-API-002:** ufbx's `scene->nodes` is sorted by depth, not in file or outliner
  order (a sibling comes before an earlier sibling's child). Walk `root_node->children`
  depth first for the order an Object List should show.
- **LESSON-TEST-008:** with `USERPROFILE` redirected to a scratch folder (LESSON-TEST-006)
  the native Windows file dialog fails with "Location is not available" until
  `<profile>\Desktop` exists, and Qt writes `preferences.ini` under
  `<profile>\AppData\Local\Cumadh`, not under the redirected `LOCALAPPDATA`.
- **LESSON-TEST-009:** `QCoreApplication::sendEvent` of a non-spontaneous `KeyPress` to
  a widget first offers it to the shortcut map as a `ShortcutOverride`, so a sent Space
  fires the viewport's Space hotkey unless the widget accepts the override
  (`keepKeysForWidgets`). That makes such a test prove the real keyboard path.
- **LESSON-BUILD-008:** gcc `-Wextra` (`-Wmissing-field-initializers`) rejects brace
  initialisers that omit a trailing aggregate member without a default member
  initializer; MSVC `/W4` does not. Give new members of brace-initialised structs a
  default (`std::function<...> f = nullptr;`).
- **LESSON-BUILD-009:** MSVC's incremental link can keep the old code of a function
  from a rebuilt static library: `cumadh_core.lib` held a mutated `NameAllocator` but the
  relinked `cumadh_headless.exe` did not, so a mutation run "passed". Before a mutation
  run delete the target's `.ilk` (or the exe), and grep the binary for a marker string
  to prove the mutant is in it.
- **LESSON-UI-007:** Qt's Windows 11 style draws no focus frame on the current item of
  a focused list or table (Tab into the Objects panel changed 0 pixels), and fills a
  checked item check box with the accent colour, the same as a strong selection fill.
  Every item view gets `ItemDelegate` (`app/item_delegate.h`), and `cumadh --smoke-nav`
  checks each one on screen.
- **LESSON-ARCH-002:** a bounded wait for a job that captures the caller's variables
  by reference may only give up on a job that has not started: cancel it under a lock
  the job checks before running (`RenderThread::call`). Giving up on a running job
  returns while the job still writes to the caller's dead stack.
- **LESSON-BUILD-010:** OpenSubdiv's headers use `M_PI`, which MSVC's `<cmath>` defines
  only with `_USE_MATH_DEFINES`, and it must be set before the *first* `<cmath>` of the
  file (any Cumadh header pulls it in): set it on the source file in CMake, not in a
  `#define` above the OpenSubdiv includes. The vcpkg port's CMake target is
  `OpenSubdiv::osdCPU_static` on Windows (static only) and `OpenSubdiv::osdCPU` on the
  dynamic triplets; pick whichever exists.
- **LESSON-API-003:** OpenSubdiv's `PrimvarRefiner` needs only `dst[i].Clear()` and
  `dst[i].AddWithWeight(value, weight)`, where the value is `src[j]` *or another*
  `dst[k]` (edge and vertex rules reuse face points). Small proxy structs returned by
  value from `operator[]`, with an `AddWithWeight` overload for each, interpolate
  straight into `std::vector<Vec3>` with no copy into OpenSubdiv's vertex types.
- **LESSON-PERF-004:** an OpenSubdiv refiner refined one level (`fullTopologyInLastLevel`
  off) costs about 506 bytes per vertex of the level below for quads (730 for a
  triangle base), about 1.5 times the new level's own arrays: the peak while adding a
  level is 2.5 times what the level keeps. Keeping refiners between operations would
  cost more than the levels; rebuild one per re-smoothing instead (ADR-008).
- **LESSON-TEST-010:** a refusal shown with `QMessageBox::open()` is window-modal: in a
  smoke test the next synthetic keys go to the box, not the main window. Close the box
  (and reactivate the window) before the next key step.
- **LESSON-BUILD-011:** Windows PowerShell 5.1 `Set-Content -Encoding utf8` writes a
  UTF-8 byte-order mark. Edit sources with the Edit tool or Python, not PowerShell.
- **LESSON-TEST-011:** Windows private bytes (commit charge) count memory whether it is
  resident or paged out, so a memory-estimate check can run past free RAM (paging makes
  it slower, not wrong): level 6 of a 10 k-quad base (8 GB peak) was measured on a
  machine with 6 GB free.
- **LESSON-TEST-012:** a Catch2 `SECTION` inside a loop is entered once per run of the
  test case, in the first iteration only; the other iterations skip it silently (a
  partial-vs-full re-smoothing test ran its edits on one mesh of four). Loop over
  scenarios with a `switch`, or use `DYNAMIC_SECTION` with a name per iteration.
- **LESSON-BUILD-012:** Python on Windows writes `\r\n` in text mode, and a script saved
  by PowerShell carries `\r\n` into every string it inserts. Open files with
  `newline=''` (read and write) when editing sources from Python, and check with
  `open(f, 'rb').read().count(b'\r')` before committing (git only warns).
- **LESSON-BUG-005:** a full re-smoothing rewrites every final position as `smoothed +
  frame * detail`, which differs by an ulp from a position stored as given, so a local
  re-smoothing that leaves untouched vertices alone was "wrong" everywhere outside its
  region. Store the position the offset rebuilds (`MultiresMesh::setPositions`) and both
  agree bit for bit.
- **LESSON-API-004:** OpenSubdiv's arithmetic can be replicated bit for bit: a refiner
  built from a level's own faces re-derives boundary sharpness and corners (one face, two
  edges) each time; `PrimvarRefiner` adds face weights, then edge weights, then the
  vertex weight, with edge faces in face order and vertex faces and edges
  counter-clockwise from the lowest face (or the face whose boundary edge leaves the
  vertex); a quad's child *j* holds its edge child at corner *j* + 1 (other n-gons at 1).
  The sources are in `D:\vcpkg\buildtrees\opensubdiv\src` (vtr/level.cpp,
  vtr/quadRefinement.cpp, far/primvarRefiner.h, sdc/catmarkScheme.h).
- **LESSON-TEST-013:** the mutation script restores a source file with `git checkout`
  but leaves the mutant's executable in place; a test run straight after it tests the
  mutant (a correct test looked broken). Rebuild, deleting the executable, before
  trusting any run after a mutation session.
- **LESSON-PERF-005:** ordering a 10 M-face base for its BVH took 3.7 s with
  `std::nth_element` and an axis-switching comparator; one comparator per axis and
  subtrees on 16 threads (each on its own range of items, so the result is the same)
  took it to 0.9 s. A per-vertex minimum (owner rank) parallelises with a
  compare-exchange loop on `std::atomic_ref`, and stays deterministic because a minimum
  does not depend on order.
- **LESSON-PERF-006:** a partial buffer upload submitted and waited on separately
  (`submitAndWait`) queues behind the frame already submitted, and that frame waits on
  its swapchain image: every patch waited a vsync (16 ms at 60 Hz), though the copy took
  microseconds. Record such copies into the next frame's own command buffer (a barrier
  on earlier vertex reads orders them on the queue) with a staging buffer per frame
  slot; nothing waits.
- **LESSON-PERF-007:** a render loop that takes queued work at the top and then blocks on
  the frame fence and image acquire makes work that arrives during the block wait a
  whole extra frame. Take the queue again after the waits, right before recording.
- **LESSON-UI-008:** two items of one menu with the same mnemonic letter make the key
  cycle between them instead of triggering either (Sculpt > &Sculpt and "Adjust Brush
  &Size"); a SendInput test then loses the next click to the still-open menu. The
  smoke's unique-mnemonic check covers the menu bar, not items inside a menu.
- **LESSON-TEST-014:** a Catch2 test name with a non-ASCII character ("§3") failed under
  ctest on Windows in 0.03 s (discovery and run disagree on the name's encoding) while
  the same test passed when run directly. Keep test names ASCII.
- **LESSON-ARCH-003:** once a new level arrives with its BVH already built
  (`buildNextLevel(true)`), `rebuildLevel` of a level nothing below had changed still
  refit it and marked every leaf dirty, so the first dab's patch covered the whole
  level. Mark leaves only when something was recomputed.
- **LESSON-BUILD-013:** `Set-Content -Encoding ascii` (PowerShell 5.1) turns every
  non-ASCII character into `?` (a `§` in a comment); like LESSON-BUILD-011, edit sources
  with the Edit tool or Python.
- **LESSON-TEST-015:** a golden that shows a brush acting on relief must start from
  relief the brush acts on. Fill raises only what lies below the dab's area-weighted
  plane, and on a convex sphere (or along a ridge's crest) nothing does, because the
  plane includes the ring of faces around the dab: its first golden moved 186 vertices
  and changed 0 pixels. It now fills the Knife groove, which needed the image harness
  to show fixtures after their baseline, not in enum order.
- **LESSON-UI-009:** a dock's minimum height adds to the main window's: 17 brush buttons
  held the window taller than `cumadh --golden-brushes`' 800x600 viewport (it got
  800x638 and failed "narrower than 4:3"). A harness that needs an exact viewport size
  hides the docks first and activates the layout before resizing.
- **LESSON-TEST-016:** GitHub Actions jobs refused for billing (a failed payment or the
  spending limit) show as failed in 3-6 s with no log; `gh run view --log-failed` says
  "log not found" and only `gh run view <id>` prints the annotation giving the reason.
- **LESSON-TEST-017:** two agents driving real apps with SendInput on one desktop share
  the mouse, keyboard and foreground window: one agent's Shift+D, clicks and drags
  landed in the other's window (levels added, a stroke dragged across the sphere, the
  window closed by the other's Alt+F4). Before a SendInput session check that no other
  `cumadh.exe` runs (`tasklist`), address the window by the process you started, and never
  trust a frame taken while another app of the project is open. The saved dock layout
  of a reused scratch profile also moves the panels: start each session from a fresh
  profile.
- **LESSON-ARCH-004:** a worker thread must own (share) what it uses, not borrow it from
  a sibling object: Qt deletes a widget's children in creation order, so the viewport
  (the scene's and the mesh lock's owner, created first) died before the controllers
  whose destructors joined the workers, and quitting right after a stroke freed both
  under a worker still behind (M2 review B1). Share ownership (`shared_ptr`, aliasing
  into the scene) and also join workers explicitly in the owner's close/destructor and
  after `exec()` returns; never rely on destruction order.
- **LESSON-ARCH-005:** "the UI thread dispatches undo" is not a protocol while the worker
  calls the stack itself: the UI thread cleared the same `UndoStack` on Import during an
  undo job (M2 review B2). Lend the one command to the worker and make the stack refuse
  every change until the owner settles it; refuse scene changes while a job runs.
- **LESSON-TEST-018:** a GUI started by `cmake -P` `execute_process` on Windows starts
  hidden (the child gets SW_HIDE), so the window is never exposed and a smoke test sees
  no frames. Repeat a GUI test as several ctest entries instead of a CMake loop script.
- **LESSON-UI-010:** `QScrollArea::ensureWidgetVisible` scrolls to the widget's
  input-method cursor rectangle when it has one, so a focused spin box is shown only as
  far as its caret. To keep a whole focused control in view, `ensureVisible` its centre
  with half its size as margins (`app/scroll_focus.h`).
- **LESSON-TEST-019:** a deterministic stand-in for "the worker is behind" is a helper
  thread that holds the mesh lock (`MeshLockHolder`, `app/smoke_concurrency.cpp`): the
  worker blocks at a known point, and the lock must be unlocked by the thread that took
  it (`std::timed_mutex`), so the helper releases it on request or on a timeout even
  while the UI thread is blocked joining the worker.
- **LESSON-PERF-008:** code sized for a dab (a few thousand vertices) can be quadratic-ish
  or allocation-bound at a layer's scale (a million): `leavesOwning` pushed one entry per
  vertex and sorted them (tens of milliseconds); a flag per leaf is linear. And a loop that
  must stay bit-exact can still go parallel if each thread owns its outputs and sums them
  in the same order the serial code did: the vertex patch's normals are summed per group
  of leaves over that group's neighbourhood in ascending face order (a layer toggle at 5 M
  faces: p95 1036 ms -> 69-87 ms, `core/math/parallel_for.h`).
- **LESSON-ARCH-006:** when a sum of stored terms must be bit-exact across undo, skip
  terms by *value* (an exactly zero offset), never by *storage* (an allocated block):
  undo writes a zero back into a block the stroke allocated, and `x + 0` turns a `-0.0`
  into `+0.0`, so skipping by allocation would make the bits depend on history.
- **LESSON-TEST-020:** `cumadh.exe` is a Windows GUI program: PowerShell's call operator
  (`& cumadh.exe --bench-layers ... > out.json`) returns at once and the redirected stdout
  stays empty. Run benchmarks with `Start-Process -Wait -RedirectStandardOutput` (or
  through ctest).
- **LESSON-TEST-021:** a benchmark that builds and edits a mesh in core before showing it
  leaves BVH leaves marked dirty; the full upload makes them stale, but the first patch
  then carries the whole level (a first "toggle" of 735 ms). Take the dirty leaves after
  a full upload in such harnesses.
- **LESSON-BUG-006:** a command helper that resets per-call state (`LayerCommand::begin`
  clears the list of changed vertices) must not run before `undo()` reads what `redo()`
  recorded there: Merge Down's undo restored nothing until it read the list first.
- **LESSON-TEST-022:** a Catch2 test spec splits on commas, so running a test whose name
  holds a comma by name ("...bit-exact, and so is redoing them") matches nothing; a
  mutation rig that treats a non-zero exit as "killed" then counts the mutant killed.
  Escape commas (`\,`) and treat "No test cases matched" as a rig error.
- **LESSON-BUILD-014:** Python's `open()` on Windows defaults to the ANSI code page
  (cp1252): a script that reads a UTF-8 source that way round-trips the existing bytes,
  but a `§` it inserts is written as the single byte 0xA7, which is not UTF-8 (the freeze
  slice's first edit of `brush_op.cpp`). Always pass `encoding="utf-8", newline=""`, and
  check new non-ASCII text with `bytes.decode("utf-8")`. Long Markdown with backticks and
  apostrophes also failed to parse as a Bash heredoc in the agents' tool: write such
  text with the Write tool and apply it with a script (as LESSON-BUILD-006).
- **LESSON-TEST-023:** a mask painted by accumulation (`f + (1 - f) w` per dab) never
  reaches exactly 1 where no dab's centre lands (best vertex 0.999998 after a Strength 100
  stroke), so "frozen" (exactly 1, PRD M3 "move 0.0") needed a snap (within 1e-3). The
  test that found it counted vertices at exactly 1; checking `> 0.99` would have hidden it.
- **LESSON-ARCH-007:** per-vertex data of a subdivision level kept on the level's `Mesh`
  (the freeze mask, ADR-014) travels with the level through copies, level deletes and
  their undo, the GPU upload and the vertex patch with no new plumbing; kept beside it in
  `MultiresLevel` it would have needed each of those paths extended.
- **LESSON-TEST-024:** a guard that only defends against a last-bit change survives its
  mutant if the test checks bits alone: removing the freeze slice's write filter (fully
  frozen vertices are not written) left every frozen position, base detail and layer
  offset bit-identical, because a zero weight round-trips through `setPositions` exactly
  on these meshes. The filter's observable effect is that frozen vertices are not in the
  undo record (nor re-smoothed); the test now checks that, and kills the mutant.
- **LESSON-UI-011:** Qt does not hide a dock widget that is behind another in a tab
  group: it moves it outside the window and keeps `isVisible()` true, so Tab, mnemonics
  and shortcuts still reached about twenty controls nobody could see, and a dock's
  `toggleViewAction()` hid a background panel instead of bringing it forward (M3 review
  B1). Tell "on screen" by `isVisible() && !visibleRegion().isEmpty()`; disable an
  off-screen panel's content (`app/dock_panels.h`), and make View commands show, raise
  and focus. `cumadh --smoke-nav` walks a full Tab round from every panel.
- **LESSON-TEST-025:** focus that reaches the viewport's `QWindowContainer` comes back to
  it asynchronously, after the embedded window is activated: a check that moved focus
  into a panel right after a Tab round landed on the container saw its focus stolen a few
  events later. Let queued events drain (100 ms) between keyboard steps.
- **LESSON-TEST-026:** Catch2 assertions are not thread-safe: a `REQUIRE` inside a
  `parallelFor`/`WorkerPool` chunk runs on a worker thread. Record into plain data in the
  chunk and assert on the calling thread afterwards.
- **LESSON-BUILD-015:** Windows PowerShell 5.1 `Get-Content` without `-Encoding` reads a
  BOM-less UTF-8 file as the ANSI code page; writing it back as UTF-8 double-encodes every
  non-ASCII character ("0–%3" became "0â€“%3" in a tr() string). MSVC compiled it without
  a word; Linux `cumadh_smoke_multires` caught it in the level indicator. Edit sources with
  the Edit tool or Python (`encoding="utf-8"`), never a PowerShell read-modify-write.
- **LESSON-PERF-009:** a per-vertex factor that is cheap (0.1 µs) is not cheap per dab at
  5 M faces: a stamp's 0.5-0.9 ms a dab put the stroke worker behind 200 Hz and tripled
  p95 latency. `parallelFor` starts threads per call (fine for a layer toggle, too dear
  200 times a second); a pool whose threads sleep between dabs (`core/math/worker_pool.h`)
  shares the work with the bits unchanged.
- **LESSON-PERF-010:** a whole-level layer toggle at 5 M vertices is bound by memory, not
  arithmetic: the canonical final reads every visible layer's offset per vertex (10
  layers x 60 MB, plus smoothed, frame and detail), and the patch zeroes 140 MB of fresh
  pages. Parallel listing, leaf flags and allocation took the apply step from about
  160 ms to 100 ms; an incremental sum (add or subtract one layer) would read a tenth as
  much but is not bit-exact with the canonical bottom-first order, which undo relies on.
- **LESSON-API-005:** OpenImageIO treats alpha as associated by default: its PNG and
  TIFF readers multiply colour by an unassociated alpha, and the writers divide, so a
  16-bit RGBA PNG did not round-trip bit for bit. Pass `oiio:UnassociatedAlpha = 1` both
  in the reader's config spec and in the writer's spec (`io/image/image_io.cpp`).
- **LESSON-BUILD-016:** in vcpkg manifest mode a transitive port's `default-features:
  false` (OpenImageIO's on `tiff`) does not turn its defaults off; only the top-level
  manifest can. To keep LZMA out of libtiff and bzip2/LZMA/zstd/OpenSSL out of
  minizip-ng, `vcpkg.json` names both with `default-features: false` (and a `$comment`
  saying why). Check `vcpkg install --dry-run` for what will actually be built. Also: the
  OpenImageIO port at our baseline lists OpenColorIO as a plain dependency, so it is
  built whatever the port's features say.
- **LESSON-BUILD-017:** a link-graph check cannot keep a header out of a target that
  shares vcpkg's include folder: every vcpkg package installs into one `include/`, which
  any vcpkg dependency (spdlog) adds, so core could `#include <OpenImageIO/imageio.h>`
  and even link inside an executable that also links `cumadh_io`. A source scan
  (`cmake/CheckHeadlessIncludes.cmake`, a ctest) closes that.
- **LESSON-TEST-027:** test a numbering's corners: UDIM tiles are 1001 + u + 10 v with
  u 0..9, but the four-digit range ends at 9999, so the top row stops at u = 8. The first
  `udimTile` checked u and v separately and returned 10000 for (9, 899); a test at the
  range's corner found it (and an expectation of 9999 there that was wrong too).
- **LESSON-PERF-011:** at 8 k a paint dab reaches about 400 k texels, so a few
  nanoseconds per texel decide the budget. Decoding, blending and re-encoding an 8-bit
  sRGB texel through out-of-line functions whose tables sat behind a function-local
  `static` (a thread-safe initialisation check on every call) cost 45 ns; inline
  functions over a namespace-scope table, an sRGB encoder that starts from a 4096-bin
  guess instead of a binary search, and one reciprocal instead of three divisions cost
  16 ns, and a whole dab about a fifth less. Time the inner loop's parts on their own before
  guessing (the paint slice did it in `cumadh_paint_bench`), and keep per-texel helpers in
  headers.
- **LESSON-BUILD-018:** a class holding `std::map<int, std::vector<std::unique_ptr<T>>>`
  gets an implicit copy constructor that is declared (the map's copy constructor is not
  constrained) but cannot be instantiated; a `std::vector` of such objects then fails in
  MSVC with C2672 "'std::construct_at': no matching overloaded function" when it grows,
  because the map's move constructor is not `noexcept` and the vector copies instead.
  Delete the copy operations explicitly (`paint::TiledTexture`); the vector then moves.
- **LESSON-BUILD-019:** `tools/check_format.py` passes every source on one command line,
  which passes Windows' 32 k limit from an agent worktree's deeper path (WinError 206).
  Run `clang-format --dry-run -Werror` on the changed files instead.
- **LESSON-PERF-012:** a time measured from the start of a batch must restart at every
  item boundary inside it: the stroke worker timed each stroke of a multi-stroke batch from
  the batch's start, which looked like a phase costing two to five times the timed ones
  (TD-009). Cross-check any summed worker time against wall time: 49 s of work in 18 s is
  impossible, and a test can assert the sum never exceeds the wall clock.
- **LESSON-PERF-013:** a per-sample time is not a latency budget at a sample rate: the CPU
  paint benchmark's 14 ms per pen sample "fits" 32 ms, but at 200 Hz a sample arrives every
  5 ms, so the worker falls behind without bound and latency becomes backlog. Compare work
  per sample with the sample interval first; then make the cost per batch sublinear in its
  samples (a capped brush resolved once per batch: about one dab plus the strip the pen
  moved).
- **LESSON-ARCH-008:** a GPU texture changed in place by patches must start in a known state
  (cleared to zero, as the empty composite is) and take its patches in the order the data
  changed; a patch for an image not yet made must wait, not be dropped, and a restarted
  render thread needs the writer to send everything again. Building the mips on the CPU with
  the full upload's own floats and order made the patched image equal a full upload byte for
  byte, which a GPU blit could not promise.
- **LESSON-TEST-028:** frames compared pixel for pixel after synthetic strokes include the
  brush cursor ring left where the pointer stopped: hide it before the capture.
- **LESSON-UI-012:** at the main window's level (menu bar, panel labels and buttons) single
  letters run out: every letter of "Paint" was taken (Preset, Far clip, Field of view, Near
  clip, Tangent), so the Paint menu has no mnemonic, as the Freeze brush has none. Inside a
  menu, check its items' letters too (Paint Mode, Merge; Dry Brush, Duplicate; Paint Erase,
  Delete clashed).
- **LESSON-BUILD-020:** in the agents' Bash tool a stray `python - <<'EOF'` with an empty
  heredoc left a console Python whose pyreadline3 failed on every prompt in a loop, writing
  64 MB of tracebacks until killed. Run scripts from files, and check `Get-CimInstance
  Win32_Process` for your own leftover interpreters by start time before finishing.
- **LESSON-PERF-014:** a GPU's division and square root are not the CPU's: Vulkan allows 2.5
  ULP for `a / b`, and float paint weights sampled through a high-frequency stamp or stencil
  differed from the CPU in 0.08 % of texels by more than 2^-18. Refining the hardware's
  quotient with Markstein's step (remainder `a - q b` computed exactly by Dekker's product,
  correction added by `fma()`) and the root the same way made 64 GPU paint cases equal the
  CPU bit for bit on an RTX 3080 (ADR-023). Do not rely on `fma()` alone: Vulkan does not
  promise it is fused, and lavapipe splits it.
- **LESSON-BUG-007:** `const std::shared_ptr<const T>& f() const { return m_member; }` with a
  `std::shared_ptr<T>` member returns a reference to a converted temporary. MSVC `/W4` said
  nothing; gcc `-Werror=return-local-addr` caught it (LESSON-BUILD-004's gcc pass). Return such
  a pointer by value.
- **LESSON-ARCH-009:** a composite tile computed with an allocated but empty layer tile is not
  bit-equal to one computed without it: `(a x c) / a` moves a float by an ULP. A GPU stroke
  composites every tile it touches with the painted layer's live tile; tiles it touched but
  never painted, which the layer did not hold, must keep the composite from before the
  stroke (as PaintStroke::finish drops them), or undo of a float layer is not bit-exact.
- **LESSON-PERF-015:** reading a whole 8 k stroke back at pen-up is about 80 MB (layer and
  composite tiles) and stalled the worker for about 90 ms, which delayed the next stroke's
  first samples. Read back the tiles the brush has left while the stroke goes on, without
  waiting (complete them when the GPU's fence has signalled), so pen-up waits only for the
  last dabs' tiles.
- **LESSON-TEST-029:** a smoke test that runs cases synchronously on the UI thread for minutes,
  waiting on the render thread, can make the system treat the window as hung and hold up its
  presentation, and with it the render thread: readbacks timed out only in the long run. Let
  the UI thread handle its events between cases.
- **LESSON-BUILD-021:** Python on Windows writes `\n` as CRLF in text mode: an edit script that
  read with universal newlines and wrote back in text mode turned LF sources into mixed
  endings. Read and write bytes (or `newline='\n'`) when editing sources from Python.
- **LESSON-ARCH-010:** two components that each enforce "the budget" from different numbers
  will disagree at the edge: the GPU tile cache planned up to one pool's limit while the engine
  refused past a smaller total over pools, masks and pyramids, so on a 4 GB card nearly every
  job was refused (M4 review B2). Keep one ledger that every allocation reserves in *before* it
  is planned (`paint/gpu_budget.h`), give the parts that cannot evict (masks, pyramids) a
  headroom of their own, and make a refused reservation change nothing.
- **LESSON-BUG-008:** an exception that leaves a `std::thread` or `QThread` function calls
  `std::terminate`: a hostile file that ran a job out of memory ended the application without a
  word. Catch at every thread entry (`core/math/run_catching.h`) and hand the failure to the
  owner as a result; raw threads that fan work out keep an `exception_ptr` per thread and
  rethrow on the caller's after joining.
- **LESSON-ARCH-011:** never allocate from a size only a container claims (a zip entry's
  recorded size, an image header's dimensions): a 1 MB file declared 1 GiB and a 69-byte PNG
  header 1 GiB. Derive the size from what the content must be (the manifest's counts, a blob's
  own head, a channel's side), refuse a mismatch before allocating, and estimate a whole
  derived structure (a multires stack rebuilt from its base) against a budget before building
  any of it.
- **LESSON-TEST-030:** a check that "every block shows the document" must start from a state
  where every block was shown: the fallback smoke's first version failed on blocks the test
  had never displayed, not on the code. Show the starting state first, as the real app does.
- **LESSON-UI-013:** settings in device pixels derived from logical ones (the freeze stripes'
  12 logical pixels) must be applied when the window is made *and* on every scale change
  (`QWindow::screenChanged`, `QEvent::DevicePixelRatioChange`); applying them only on a menu
  change left the renderer's default (scale 1) in place until then. Keep a ctest at
  `QT_SCALE_FACTOR=2`, since Linux xvfb runs at 1.
- **LESSON-BUILD-022:** LESSON-BUILD-006 again, worse: a doubled backslash before a zero in a
  Python heredoc reached Python as `'\0'` and wrote a NUL byte into `main.cpp` (grep then
  called it a binary file).
  Never put backslashes in a heredoc; check new text for control bytes.
- **LESSON-API-006:** xatlas's `PackOptions::rotateCharts` places a chart *transposed*
  (x and y swapped), which is a mirror image, not a rotation: a texture on such a chart shows
  flipped. `rotateChartsToAxis` is a true rotation. Auto UV keeps the first off and checks
  every chart's UV winding (`src/uv/uv_pack.cpp`, ADR-025).
- **LESSON-TEST-031:** a panel that opens during a smoke test (Auto UV brings UV Layout
  forward) takes width from the viewport, so every later frame has another size and a
  pixel comparison with an earlier frame fails at 100 %. Open such panels before the first
  captured frame.
- **LESSON-PERF-016:** vendored third-party code built unoptimised in debug can dominate the
  debug test run: one xatlas unwrap took 16 s, 3.9 s with xatlas at /O2 (its own directory,
  so dropping `/RTC1` touches nothing else, `src/uv/xatlas/CMakeLists.txt`).
- **LESSON-API-008:** a maximum flow is not unique, and an algorithm built on one may depend on
  which it gets: QuadriFlow's integer solve, given LEMON's push-relabel `Preflow` in place of
  Boost's Boykov-Kolmogorov, still found the full flow but made 4 422 quads for a 20 000 target
  (Boykov-Kolmogorov's short augmenting paths give 20 008). Swap a solver only with a check of
  the result's quality, not of its value.
- **LESSON-PERF-017:** compiling a library with OpenMP also turns on Eigen's own OpenMP use:
  `SparseLU`'s small dense kernels then started threads per block and each solve of QuadriFlow's
  final pass took 10 s instead of 0.05 s. Define `EIGEN_DONT_PARALLELIZE` when OpenMP is wanted
  for other loops, and time each stage before and after enabling threads.
- **LESSON-API-007:** QuadriFlow's `main.cpp` calls `ComputeIndexMap()` with `with_scale = 0`,
  so its final position pass evens the quads out again whatever the scale field says, and its
  "adaptive" mode changed nothing measurable; the scale reaches the result only with
  `ComputeIndexMap(1)`. Read what a demo program passes before trusting a flag's name.
- **LESSON-TEST-032:** measure a remesh option against the true feature, not a proxy derived
  from the same discretisation: the frozen border's own contour (a smoothed binary mask) wiggles
  by about 0.07 quad sides, which hid both the failure and the fix; distances to the true curve
  (y = 0.3 on the generator's surface) told them apart.
- **LESSON-BUILD-023:** the agents' sandbox refuses `python - <<'EOF'` with non-trivial content,
  `git -C <computed path>` and nested `powershell` calls from Bash; write scripts to files in the
  scratchpad and run them (LESSON-BUILD-006, -014, -022), and keep git on the worktree itself.
- **LESSON-PERF-018:** before shrinking a solver's input, find what it actually solves on:
  QuadriFlow splits every edge longer than half a target quad's side, so decimating a 2 M scan
  below about 10 triangles per quad only gives it more to split (576 k faces solved on at 10 per
  quad, 675 k at 20, 2.03 M without). Time each stage with the internal mesh size printed
  (a scratch `fprintf` in `ComputeIndexMap`, reverted) before choosing the ratio.
- **LESSON-PERF-019:** greedy half-edge collapse with one priority queue was 16 s for 2 M -> 400 k
  triangles: the cheap target vertices gather huge fans, and recosting every neighbour after
  each collapse grows with the fan. Passes (cost all, sort, take cheapest first, each vertex
  moved or moved onto once a pass) took 3 s, and freezing only the two ends, not the whole
  1-ring, halved the passes; costs stay exact because only the target's quadric changes.
- **LESSON-TEST-033:** a release benchmark on a shared laptop varies by 3-4 s between runs
  (24.0 / 27.6 / 24.4 s for the same remesh) with other agents and WSL busy; record the CPU load
  beside the times, and keep a margin under a time must rather than a single quiet run.
- **LESSON-API-009:** QuadriFlow follows a constrained orientation field only where it has room:
  its field met the guide curves' constraints to a thousandth of a degree, yet the quads near
  them came out at random angles (22 degrees, as unguided) until a loop spanned about seven
  quads; and its `propagateConstraints` sets every carried weight to 1, so soft weights must be
  set after it, on the finest level. Check the field against the constraints and the mesh against
  the field separately before tuning the constraints (ADR-026).
- **LESSON-BUG-009:** `for (const auto& p : make()[i])` in C++20 iterates a dangling reference:
  the temporary `make()` returns dies before the loop body runs (only C++23 extends it). The
  guide smoke's stroke had zero points; keep the container in a named variable first.
- **LESSON-TEST-034:** synthetic input through `qt_handleMouseEvent` may be delivered after the
  smoke's next poll: a check that a stroke "finished" by `strokeInProgress()` alone can run before
  the press arrives. Wait for the stroke worker's finished count to reach the strokes sent.
- **LESSON-TEST-035:** `catch_discover_tests` gives every discovered case the same ctest
  properties, so one case cannot get its own TIMEOUT. Tag it hidden (`[.]`, left out of
  discovery) and register it with a plain `add_test(... COMMAND cumadh_headless "[its-tag]")`
  carrying the TIMEOUT: a case that can loop forever on a regression then fails the suite
  instead of hanging it (`cumadh_remesh_degenerate_input`, M5 review).
- **LESSON-BUG-010:** a vendored solver's set-up loops are not covered by Cumadh's cancel checks
  (only between its steps): QuadriFlow split edges forever on a zero-area input, and Cancel
  could not stop it. Validate degenerate geometry before handing it over, and bound the
  vendored loop too, for inputs that pass the check.
- **LESSON-BUILD-024:** vcpkg's Qt at our baseline has no `windeployqt` (`qttools` is built with
  Linguist only), so Windows deployment is CMake's own: `install(RUNTIME_DEPENDENCY_SET)` resolving
  from the build output folder plus the plugins by `$<TARGET_FILE:Qt6::...Plugin>`, and a `qt.conf`
  (`Prefix = .`, `Plugins = .`) so the installed copy never reads the build machine's Qt prefix.
  Prove self-containment by listing the running process's modules with a PATH of System32 only
  (ADR-027). CMake 4.1+ also warns (CMP0207) until the policy is set where the rule is declared.
- **LESSON-BUILD-025:** WiX 5 gotchas met in one slice: `<File Source="!(bindpath.x)cumadh.exe">`
  installs a file literally named `!(bindpath.x)cumadh.exe` unless `Name` is given; `WixUI_InstallDir`
  already defines `ARPNOMODIFY` (a duplicate is a link error); `ARPPRODUCTICON` lands in
  `HKLM\Software\Classes\Installer\Products\<packed>\ProductIcon`, not the Uninstall key's
  `DisplayIcon`; and a per-machine Start-menu shortcut passes ICE38/43/57 only with an HKCU key
  path. `wix build` does not run ICEs: run `wix msi validate` on the result.
- **LESSON-TEST-036:** a smoke that must prove a file "survives a real quit" ends through
  `MainWindow::close()` (closeEvent: the unsaved-changes question, then stopBackgroundWork; the
  last window closing returns 0 from `exec()`), not `QCoreApplication::exit`, and checks the save
  cleared the modified state first, or the close would wait on the Save / Don't Save dialog. Arm
  a timer that fails the run if the process is still alive (`--smoke-workflow`, M6 slice 2). On
  the work desktop the same synthetic strokes gave bit-identical levels in the debug build and
  the installed release build (equal fingerprints); do not rely on that across machines.
- **LESSON-BUILD-026:** on macOS Qt opens the Vulkan loader by its bare name ("vulkan", version 1),
  and `dlopen` of a bare name searches only the system's folders and `DYLD_*` variables, never the
  app bundle or the executable's LC_RPATH. A bundled loader is reached only through `QT_VULKAN_LIB`
  (set in the platform layer before `QVulkanInstance::create`), and the loader then finds MoltenVK
  through a driver manifest in `Contents/Resources/vulkan/icd.d` (ADR-029). Also: after
  `install_name_tool` every Mach-O must be signed again (ad hoc is enough to run), or Apple silicon
  refuses to load it; and an `install(CODE/SCRIPT)` file runs without the project's policies, so
  `if(IN_LIST)` fails there (use `list(FIND)`).
- **LESSON-TEST-037:** install rules and packaging scripts for a platform you cannot run can still be
  exercised: a throwaway Linux container (`docker run --rm --name ...`) with a stub project that
  declares stand-in `IMPORTED` Qt plugin targets, includes the real `CumadhInstall*.cmake`, and puts
  fake `otool` (replaying canned `otool -l` text), `install_name_tool` and `codesign` (logging their
  arguments) first on PATH, checks the layout, the configured `Info.plist`, the licence texts and
  every command the fix-up would run, including its failure on a missing library. macOS ships bash
  3.2: dry-run the scripts in the `bash:3.2` image as well as shellcheck.
- **LESSON-TEST-038:** OpenImageIO writes an EXR's `capDate` header attribute with the second it
  was written, so two saves of the same float paint layer differ in about 20 header bytes when
  they straddle a second (1 run in 6 of the autosave-against-Save test). Compare EXR entries
  decoded (`requireSamePaint`), never byte for byte; PNG entries are byte-stable (ADR-028).
- **LESSON-TEST-039:** a failing Catch2 `CHECK(a == b)` on multi-megabyte byte vectors makes
  Catch2 format both for the report; in a debug build its text wrapper hits a debug-CRT
  assertion (`catch_textflow.cpp`) whose dialog hangs the test until ctest's timeout. Compare
  big containers into a `bool` and `CHECK` that, with an `INFO` naming what differed.
- **LESSON-API-010:** disconnecting a queued connection does not take back a call already posted:
  the event sits in the *receiver's* queue, and deleting the sender (or waiting for a thread)
  does not remove it; only the receiver's destruction does. A slot fed by `QThread::finished`
  must check the call is still current (a generation number, or the thread pointer) before it
  touches state that a shutdown path has already torn down (autosave review B1, `cumadh_smoke_autosave`
  step 4 reproduces it: wait for the thread without processing events, shut down, then process).
- **LESSON-BUG-011:** never order files by wall-clock names or times when the order decides what
  is deleted: this desktop's clock stepped back an hour on 2026-10-09, and autosaves named by UTC
  time would have pruned the newest first. Number them per folder, and compare a file's time only
  for equality with a time recorded earlier, never "newer than" across a possible clock step
  (autosave review F2).
- **LESSON-TEST-040:** CMake's `execute_process` starts a Windows program hidden
  (`STARTF_USESHOWWINDOW` with `SW_HIDE`), and Windows applies that to the program's first
  `ShowWindow`: Cumadh's window stayed hidden, the viewport was never exposed and the smoke timed
  out waiting for frames (ctest's own launches show it). A smoke driven from a `cmake -P`
  script hides and shows its window once more; the second `ShowWindow` is honoured (ADR-028).
- **LESSON-BUILD-027:** to have `lupdate` scan a second target's sources (here the static library
  `cumadh_help`, whose strings `cumadh` shows), pass `SOURCE_TARGETS cumadh cumadh_help` to
  `qt_add_translations(TARGETS cumadh ...)`, not the files under `SOURCES`: extra `SOURCES` are parsed
  without that target's include paths, so `lupdate` loses the classes' namespace and files a second,
  namespace-less context ("HelpBrowser" beside "cumadh::app::HelpBrowser"), and even moved an unrelated
  `QObject::tr` string into it. `TARGETS` alone decides which targets get the `.qm` resources.
- **LESSON-UI-014:** `QTextBrowser::setSource(QUrl("page.md"))` with a relative URL does not resolve
  it against the page shown: `source()` stays relative (not a local file) and the page is found only
  through `searchPaths`. A clicked link is resolved first (`source().resolved(link)`), so tests that
  stand in for a click must resolve the same way. Every letter of "Help" was taken at the window's
  level too (Edit, String length, Clear, Preset): like Paint, the Help menu has no mnemonic, and
  `duplicateMnemonics` in a smoke is what caught it (LESSON-UI-008).
- **LESSON-ARCH-012:** a map written in a per-triangle frame (ADR-017's relative tangent space)
  cannot be decoded exactly at vertices: texels near an edge are means of samples written in two
  triangles' frames, and bilinear reading mixes them, so whatever frame the vertex picks is wrong
  for part of the value. Cumadh's re-import measured 0.33 % of the diagonal for it against 0.006 % for
  absolute tangent (smooth, per-vertex MikkTSpace frames) and object space (ADR-031). Per-face frames
  are fine only when the reader decodes per texel in the same triangle, as a renderer's texture
  lookup does not.
- **LESSON-TEST-041:** keep Catch2 test names ASCII. `catch_discover_tests` registers each case
  under its name, and on Windows ctest hands the name back to the executable through the ANSI code
  page, so "Cumadh" arrives as "Cr?" and the run reports "No test cases matched" as a failure, although
  the test passes when run directly. Also: `LevelController::undoText()` carries the menu
  mnemonic ("&Undo …"); strip `&` before comparing it in a smoke test.
- **LESSON-UI-015:** a widget with a style sheet keeps the palette it was polished with when the
  application's palette changes: Cumadh's keyboard-readable labels (widget_keys.h) kept white text on
  the Light theme's window (1.1:1) after starting under a dark Windows theme, while plain labels beside
  them followed. Setting the same sheet again polishes them anew, but not from
  `QStyleHints::colorSchemeChanged`: Qt emits it before it updates the widgets' palettes, so a repolish
  queued from it still read the old colours. Repolish once the event loop is idle after a
  `QEvent::ThemeChange` or `ApplicationPaletteChange` (colour_theme.cpp), and check a theme switch on
  the real widgets' palettes, not only on `QApplication::palette()`.
- **LESSON-TEST-042:** `QScreen::grabWindow` of the main window shows the Vulkan viewport (a native
  child window drawn by its swapchain) as a blank rectangle on Windows; the panels around it grab fine.
  Look at the viewport through its read-back frames (`--smoke-output`'s `nav_*.png`), not a window grab.
- **LESSON-ARCH-013:** a start-up cleanup that deletes user data by inference ("its file was
  saved since, so the crash copy is stale") is wrong in exactly the case it exists for: the user
  chose Later, opened the older file and saved it, and the inference deleted the only copy of the
  crash-lost work without a prompt (M6 review). Recovery data is offered, marked with what the app
  inferred, and deleted by the user; automatic cleanup only for marked copies and only after a long
  age (recovery.h, ADR-028 amendment).
- **LESSON-BUILD-028:** `std::shuffle` (like `std::uniform_int_distribution`) is specified by
  its effect, not its algorithm, so the same `std::mt19937` seed gives a different order under
  MSVC's library, libstdc++ and libc++. QuadriFlow shuffles its flow variables with it, so a remesh
  is deterministic per standard library, not across platforms: an image golden or a tight bar
  measured on Windows fails on Linux with equally valid quads (Linux check, 2026-10-10). Judge
  remesh output by metrics with margin on every platform, and keep pixel goldens of it to the
  library they were signed off on (ADR-026 amendment).
- **LESSON-TEST-043:** `QFile::setFileTime` right after `QFile::write` sets the time on Windows
  but not on POSIX: the write sits in QFile's buffer, and the flush at `close()` updates the file
  again, so its modification time becomes "now". Flush before setting the time
  (`recovery_folders_test.cpp`).
- **LESSON-BUILD-029:** linuxdeploy's `--deploy-deps-only DIR` deploys the dependencies of the
  files in DIR, not in its subfolders: given `usr/plugins` it found nothing, and the AppImage
  lacked `libQt6XcbQpa.so.6`, which only the xcb plugin loads. Name each plugin folder
  (`tools/package_linux.sh`), and keep the AppDir check that runs `ldd` on every ELF file.
- **LESSON-UI-016:** in dark mode Qt's Windows platform theme gives `QCheckBox` and `QRadioButton`
  a class palette of their own with `Base` set to the accent colour (qwindowstheme.cpp,
  `refreshPalettes`), applied when the colour scheme changes while the app runs. A custom indicator
  that fills with the check box's own `Base` then draws every unchecked box as an accent square
  (QA 2026-10, after Light -> Dark). Take the colours of the surface the box sits on (its parent's
  palette) unless a palette was set on the box itself, and test a *live* switch, not only a start.
- **LESSON-UI-017:** `QScrollArea::setWidgetResizable(true)` sizes contents that hold a word-wrapped
  `QLabel` by `heightForWidth`, i.e. to their preferred height, not the viewport's: the area scrolls
  even when the panel could fit everything at its minimum, and anything at the top can scroll away
  (the Layers list looked empty). Scroll only the part that may scroll, and size contents yourself
  when a wrapped label is among them.
- **LESSON-BUILD-031:** restoring a file with `Copy-Item` keeps its old modification time, so MSBuild
  thinks the object built from the temporary version is current and the restored code is never
  compiled (a "fixed" smoke kept failing). Touch a restored file (`LastWriteTime = Get-Date`), or
  restore it with `git checkout`, before building.
- **LESSON-TEST-044:** piping a GUI-subsystem program's output into `Select-Object -First N` ends
  the pipeline, and with it the program, once N lines arrived: `cumadh --smoke-nav` "failed" with exit
  -1. Run smokes with `Start-Process -Wait -RedirectStandardOutput` (or ctest), then filter the file.
- **LESSON-PERF-020:** a latency must measured as "pen sample to frame submitted" under FIFO
  presentation is a measure of the display as much as of the code: the M2 and M4 latency musts
  passed on a 165 Hz laptop and failed on a 120 Hz desktop (p95 24-43 ms) with the same build,
  because the driver's present queue made each frame's GPU work wait three to four refreshes for
  its image and the next frame waited on that fence. Measure latency musts at the slowest target
  refresh rate (lab monitors: 60 Hz, `--pace-hz 60` under MAILBOX) and break the render thread's
  wait into fence, acquire and present before guessing (ADR-032; the benchmarks' `pacing` block).
- **LESSON-BUILD-030:** Windows PowerShell 5.1's `Set-Content -Encoding utf8` writes a byte order
  mark; a C++ source rewritten that way gains a BOM the format check and diffs then show. Edit
  sources with the editor tools or Python (`newline='
'`), not `Set-Content`.
- **LESSON-PERF-021:** a millisecond-scale wait on Windows (condition variable, sleep) wakes on
  the 15.6 ms timer tick unless the process itself asks for 1 ms (`timeBeginPeriod`); since
  Windows 10 2004 another process's request no longer counts. ADR-032's 4.2 ms pacing wait looked
  right only because NVIDIA's Vulkan driver and the benchmarks' `Qt::PreciseTimer` (a multimedia
  timer) both raised the resolution in-process; a bare probe waited 15 ms (review B1). Test short
  waits in a process with no GPU driver loaded, and keep benchmarks from raising the resolution
  themselves (their pen clock sleeps on a high-resolution waitable timer instead).
- **LESSON-UI-018:** accepting `QEvent::ShortcutOverride` for "every key without Ctrl/Alt/Meta" on
  panel controls, to let a focused button keep Space, also made every clicked button keep B, W, X
  and the digits, so the first single-key hotkey after any panel click was swallowed (QA B1; the
  tutorial's step 2 hit it). Keep only the keys each widget kind uses (text boxes everything they
  can type; buttons Space/Enter/arrows; lists and sliders their navigation keys), and test hotkeys
  after a real click through the platform input path, not with `QAction::trigger()`.
- **LESSON-ARCH-014:** combining two overlapping mirrored dabs vertex by vertex with any rule
  g(w1, w2) that gives a single dab on the mirror (g(w, w) = w: "the nearer copy wins", the max,
  the mean) must leave a groove along the mirror: at the plane both copies weigh f(d), less than
  the peak each has at its own centre. The copies have to share the dab by how far apart they
  are, not by the weights alone (ADR-012 amendment: 1 / (1 + overlap) each, summed, with the
  overlap from the brush's stroke cross-section).
- **LESSON-BUILD-032:** Windows PowerShell 5.1's `Get-Content -Raw` reads a UTF-8 file without a
  byte order mark as the ANSI code page, so a read-modify-`WriteAllText` round trip turns "§"
  into "Â§" (tests/CMakeLists.txt, caught in the diff). Pass `-Encoding UTF8` when reading too,
  or edit with Python or the editor tools.
- **LESSON-PERF-022:** QuadriFlow's OpenMP phases collapse when every core is busy: a 196 k-
  triangle remesh to 20 000 quads took 6.4 s idle, 12.7 s beside 8 busy threads and 40 s beside
  16 (its Initialize phase 27 times slower) on a 16-thread CPU, and runs started during a build
  looked hung. Time remeshes on an idle machine, and suspect contention before the algorithm when
  one input is fast in one run and minutes in another.
- **LESSON-UI-019:** A QAbstractSpinBox gets the focus events itself and hands them to its line
  edit by a direct `event()` call, which no event filter sees: a filter watching spin boxes'
  line edits for FocusOut never fired in the real app, while a unit test that sent FocusOut to
  the line edit passed. Send test events to the widget Qt sends them to, and check the real app.
- **LESSON-UI-020:** A reflowing (height-for-width) layout's least height must follow the columns
  it is laid out with: the most columns' height as the minimum let a narrow dock squeeze the
  taller narrow tray and clip its last row; the fewest columns' height cost the Layers list a row
  at 1366 x 768. The smoke run on the primary screen never showed the clip; the installed app on
  a 150 % screen did.
- **LESSON-PERF-023:** Seam dilation has to survive the mip levels the viewport samples, not just
  bilinear filtering: each level halves the padding, and a 4 k paint texture is drawn at mip 1-3,
  so 2 texels of padding showed the transparent gutter as a hairline along every UV seam. Size
  the padding from the texture side (side / 256 here) or build the mips from covered texels.
- **LESSON-TEST-045:** Measure the thing the user sees before choosing a fix: the paint data of
  QA's saved project already had its 2-texel gutter, so "missing dilation" was ruled out in
  minutes, and a 1-D model of box-filtered mips gave the padding needed per level.
- **LESSON-BUILD-033:** This repository is worked on from more than one machine: `git fetch` and
  compare with `origin/main` before starting a session's work. The 2026-11-25 audit was made on a
  local `m5` 157 commits behind `main`, and its findings had to be re-checked.
- **LESSON-BUILD-034:** With the Visual Studio generator `CMAKE_BUILD_TYPE` is empty, so
  `if(CMAKE_BUILD_TYPE STREQUAL "Release")` around an `add_test` adds nothing on Windows ("No
  tests were found"). A release-only test is `add_test(NAME ... CONFIGURATIONS Release ...)`.
- **LESSON-TEST-046:** Do not edit sources under a background build that feeds a gate: files
  compiled before and after the edit end up in one binary, and the gate's record names neither
  tree. And a chain `build; ctest` goes on to `ctest` when the build is killed: stop the whole
  chain. Build, then gate, then edit.
- **LESSON-TEST-047:** A smoke step that needs the event loop between its actions (destroy a
  surface, create it again, wait for it) is a small state machine in the step's polled check, not
  a nested event loop in its action: injected mouse events are only delivered once the action
  has returned.
- **LESSON-PERF-024:** Read the machine before the benchmark: on 2026-11-26 the stroke latency
  came out at p95 55-95 ms against a recorded 7-9 ms with 73 GB committed on a 32 GB machine
  (WSL, an LLM server). The bench's own `availableGbBefore` and page-fault count said so. A
  latency figure means something only beside a baseline run in the same minutes.
- **LESSON-BUILD-035:** GitHub Actions on a private repository of a personal account stops when
  the included minutes or the spending limit run out, and says only "recent account payments
  have failed or your spending limit needs to be increased". Standard runners are free on a
  public repository: making Cumadh public (2026-11-27) ended three refused runs at no cost.
- **LESSON-BUILD-036:** Before a repository goes public, look for per-machine files as well as
  secrets: gitleaks found nothing, but the transfer workflow's `000_start.md` was tracked and
  held a personal email address and the name of a private repository. Untracking it leaves it
  in history, as does the commit author address; set a noreply identity before the first commit.
- **LESSON-BUILD-037:** A branch with commits "not in main" may still be fully there under
  other titles (a redone or rebased line of work). Compare its added lines with `main`'s files
  per commit, then read the few that differ, before a forced delete.
- **LESSON-BUILD-038:** vcpkg's `qtbase` with `default-features: false` has no HarfBuzz, and without it Qt's text layout drops every private-use character, so the Windows 11 style's icons (drawn from the Segoe Fluent Icons font) were all blank: submenu, combo and spin arrows, menu ticks, dock buttons. CI's prebuilt Qt has HarfBuzz, so only the local build and its MSI showed it, and no test looked. A Qt feature list trimmed by hand needs a rendered check of what the style draws, not only of what Cumadh draws.
