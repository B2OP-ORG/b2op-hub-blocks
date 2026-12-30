# B2OP Hub Editor, desktop version

The editor as a native program for Linux and Windows, in C++23. It reads and writes the same
projects as the web app in the rest of this repository.

**State:** everything the web app does works here too: hubs over USB and Bluetooth, projects in folders,
blocks, Python with the language server ty, scenes, remote controllers, live mode, firmware updates,
the documentation and the examples. Not done yet: a long test by hand on Windows.

## Build

Everything below runs in this folder, `desktop/`. First fetch the libraries (the web app does
not need them):

```sh
git submodule update --init --depth 1
```

### Linux

You need CMake 3.25+, Ninja, GCC 12+, SDL3 3.2+, FreeType 2.13+, libcurl and the header of libsystemd (Bluetooth):

```sh
sudo apt install cmake ninja-build g++ pkgconf libsdl3-dev libfreetype-dev libcurl4-openssl-dev libsystemd-dev   # Debian 13+, Ubuntu 26.04+
sudo pacman -S cmake ninja gcc sdl3 freetype2 curl systemd-libs                                  # Arch
```

```sh
cmake --preset linux-debug
cmake --build --preset linux-debug
ctest --preset linux-debug
build/linux-debug/bin/b2op-hub-editor
```

Useful options: `--doctor` (folders and external programs), `--renderer=software|gpu`,
`--widget-gallery` (every widget in every state), `--mock-hub` (simulated hubs in the list of devices).

If your distribution has no SDL3, add `-DB2OP_SYSTEM_DEPS=OFF` to the first command to build it
and FreeType from the submodules. That needs the development packages listed in
[packaging/appimage/Containerfile](packaging/appimage/Containerfile).

### Windows with Visual Studio 2022 or newer

Install the workload *Desktop development with C++*, open *x64 Native Tools Command Prompt*, and
use the same commands with the preset `windows-msvc-debug`. The program ends up in
`build\windows-msvc-debug\bin`.

### Windows programs built on Linux

Install MinGW-w64 (`g++-mingw-w64-x86-64-posix` on Debian and Ubuntu, `mingw-w64-gcc` on Arch) and
use the preset `windows-mingw-debug`. With Wine installed, `ctest` runs the tests too; it needs a
UTF-8 locale.

### Presets and options

| Preset | |
|---|---|
| `linux-debug`, `linux-release` | |
| `linux-asan` | debug with address and undefined-behaviour sanitizers |
| `windows-msvc-debug`, `windows-msvc-release` | from a Visual Studio prompt |
| `windows-mingw-debug`, `windows-mingw-release` | on Linux or in MSYS2 |

| Option | Default | |
|---|---|---|
| `B2OP_SYSTEM_DEPS` | `ON` on Linux, `OFF` on Windows | SDL3 and FreeType from the system instead of the submodules |
| `B2OP_BUNDLE_TOOLS` | `OFF` | put external programs into the package |
| `B2OP_BUNDLE_LANGUAGE_SERVER` | `ON` on Windows | download ty (pinned, checked by SHA-256) at configure time and put it into the package; the `.deb` and the full AppImage switch it on |
| `B2OP_BUILD_TESTS` | `ON` | |
| `B2OP_WERROR` | `OFF` | warnings are errors, as in CI |
| `B2OP_SANITIZE` | empty | any other sanitizers, e.g. `thread` |

## Packages

The Linux packages are built in containers, so Docker or Podman is all they need. The results are
in `build/packages/`.

| Command | Result |
|---|---|
| `packaging/appimage/build.sh` | AppImage without external programs, and its debug symbols |
| `packaging/appimage/build.sh --with-tools` | AppImage with them |
| `packaging/deb/build.sh` | `.deb` for Debian 13+ and Ubuntu 26.04+ |
| `packaging/arch/convert.sh` | Arch package, converted from the `.deb` with `debtap`. The first run downloads more than 1 GB of package lists. |
| `packaging/test-packages.sh` | installs, runs and removes all of them on clean systems |
| `cpack` in a Windows build folder | installer and zip; needs NSIS |

The `.deb` installs [udev rules](packaging/linux/70-b2op-hub.rules) that allow access to hubs over
USB. With the AppImage, copy that file to `/etc/udev/rules.d/` yourself, then run
`sudo udevadm control --reload` and plug the hub in again.

[CI](../.github/workflows/desktop.yml) builds and tests all of this, and attaches the packages to
the GitHub release when a tag `v<version>` is pushed.

## Layout

```text
cmake/          version, warnings, module helper, installed files, packages, MinGW toolchain
src/base/       foundation: results, log, paths, files, JSON, main-thread queue, processes, external programs
src/i18n/       translated texts: tr(), plurals, inline markup, choice of language
src/settings/   settings file and all settings (Schema.h)
src/undo/       every undo step of the program, in a scope for each view; see below
src/project/    projects: the format shared with the web app, folders, workspaces, zip, saving; see below
src/blocks/     blocks without a window: definitions, workspace, Blockly's JSON, layout, Python from blocks; see below
src/programs/   blocks programs in projects: scenes and remote names they use, files made again
src/scene/      scenes without a window: the model shared with the web app, geometry, Python; see below
src/preview/    the scene preview, drawn by LVGL as on the hub (LvglStage)
src/remote/     remote controller layouts without a window: the format shared with the web app, editing; see below
src/device/     hubs: protocol, links, sessions, console log, the simulated hub; see below
src/run/        projects on hubs: upload, run plan, run, reload, auto-reload, open from hub
src/live/       live mode: programs on this computer in an external Python, driving a hub; see below
src/firmware/   firmware updates: catalog, downloads, esptool, the sequence; see below
src/hwtest/     tests of a connected hub, for the app and the command line
src/python/     Python as text: the highlighting tokenizer
src/docs/       documentation without a window: guides, the reference made from the stubs, Markdown, search, examples; see below
src/setup/      what the program needs on this computer, and whether it is there: "Check setup" and --doctor
src/lsp/        the language server: protocol, client, stubs for ty, the service the editors use
src/ui/         everything on the screen, see below
src/platform/   the parts of the modules that differ between Linux and Windows
src/app/        main(), command line, --doctor
tests/          one doctest program per module, a benchmark, and a tool that takes screenshots
tools/          icons, and lsp-acceptance/: the acceptance test of a language server against our stubs
data/generated/ exported from the web app, never edited by hand (also tests/data/golden/)
data/fonts/     Noto Sans, JetBrains Mono, Lucide icons (names: tools/generate-icon-names.mjs)
data/icons/     rendered by tools/generate-icons.sh
packaging/      everything about packages
third_party/    pinned submodules and their licences; patches/ holds our changes to ImGuiColorTextEdit,
                lvgl_conf/ the firmware's lv_conf.h for the PC
```

Every folder in `src/` with a `CMakeLists.txt` is a static library made by `b2op_add_module()`
([cmake/Modules.cmake](cmake/Modules.cmake)). Public headers are in
`src/<module>/include/<module>/`; a module can include only headers of modules it lists under
`DEPENDS`.

## User interface

Dear ImGui (docking branch) draws everything; SDL3 provides the window.

| Part | |
|---|---|
| `MainWindow` | SDL window, events, choice of renderer, saved layout. Draws only when something happens (`FramePacer`): an idle window uses no processor time. |
| `MainUi` | Everything inside the window. Does not know SDL, so tests run it in memory. |
| `render/` | `Rasterizer`, our own fast drawing without a graphics card, and SDL's 2D renderer for the others. Drivers that only emulate a graphics card are not used. |
| `Look` | Palette, fonts, sizes. Use `palette().border` and `px(12)`, never a colour value or a plain number of pixels. |
| `Widgets`, `RichText`, `CanvasView` | Building blocks. Look at them with `--widget-gallery`. |
| `Commands` | Everything the user can do. Menus, shortcuts and the command palette show the same list. |
| `Panels`, `EditorHost` | Dockable windows and editor tabs. Raise the number in `kLayoutHeader` when old saved layouts no longer fit. |
| `Dialogs`, `Notices`, `FilePicker` | Questions and messages. They never block: the answer comes to a callback. |

A widget that moves calls `wantFrameIn()` while it is visible; otherwise its next frame is drawn
only at the next event. Work from other threads arrives through `base::MainQueue`, which wakes the
window.

To see the interface without starting it, and to compare before and after a change:
`build/linux-debug/bin/b2op_screenshots <folder>`. The pictures are QOI files, which GIMP and
ImageMagick open.

The software renderer is compared with the pictures in `tests/data/pictures/`. After an intended
change, write new ones with `B2OP_UPDATE_PICTURES=1 build/linux-debug/bin/b2op_test_ui` and look at
them. `build/linux-release/bin/b2op_benchmark` measures it.

ImGui is pinned to 1.92.9b. From 1.93 on it smooths edges with textures, for which the rasterizer
has no fast path: measure before updating. ImGui has no support for screen readers; the interface
can be used entirely with the keyboard and enlarged.

## Projects

A project is a folder with its files and `b2op-project.json`, exactly as the web app's folder storage
writes it. Files that the web app writes are written byte for byte the same here:
`tests/project/WebCompatTest.cpp` checks this against `tests/data/golden/projects.json`, which
`npm run export-desktop` makes with the web app's own `src/project/serialize.ts`.

| Part | |
|---|---|
| `Project`, `Manifest` | The project in memory and its manifest. Unknown fields of the manifest are kept. |
| `Folder` | Reads and writes project folders: only changed files, deletes only files it read or wrote, never hidden folders, caches or files that another program changed meanwhile. Notices outside changes by modification times. |
| `Workbench` | The open projects (several at once), saving shortly after a change, on focus loss, before running and on exit, outside changes and conflicts, workspaces, recent projects, and a lock per project so that two copies of the program do not change the same one. Files are read and written on a thread of its own. |
| `ui/projects/` | Explorer, Projects panel, start page, text and image documents, the Hubs dialog. |

New and imported projects go to `B2OP` in the documents folder, or the folder chosen in Settings →
General (`projects.defaultFolder`) or with "Put new projects here" in the Projects panel. Every
workspace can leave that panel's list, the default one too; it comes back when a project is put into it.

Until the scene editor exists, files with a `# __scene__:` header show their Python read-only, so that
the header and the code cannot disagree.

`Runner` (`src/run/`) uploads only changed files, with records per project and hub in the data folder
(`uploads.json`). Boards without SD card hold one project in `/`, beside the firmware's files
(`src/device/firmwareFs.json`, built in); replacing another project there asks first.

## Python from blocks

A blocks file is `# __blocks__: <workspace JSON>`, a line break and the Python made from the blocks.
`blocks::workspaceToPython()` ports the web app's `src/codegen/pythonGen.ts`, the generators in
`src/blocks/generators/` and Blockly's own Python generators (`blocks/Codegen*.cpp`). It must write the
web app's Python byte for byte: otherwise opening a file in the other app changes it. The golden files in
`tests/data/golden/codegen/` hold that Python: every block type with every dropdown value, every input
empty, with its shadow and with real blocks, operator precedence pairs, random programs, and every
workspace the web app's codegen tests generate (recorded by running them, `scripts/desktop-codegen*.mjs`).

The block editor writes the file after each finished edit, and when the scenes or remote names a
program uses change, every blocks file of the project is made again, also those no editor shows
(`ProjectUi`). The Python can show beside the blocks; the selected block's lines are marked there. For
that the generator runs a second time with markers around each statement and uses their lines only
when the code came out the same.

**Adding or changing a block** takes both places:

1. In the web app: definition (`src/blocks/defs/`), generator (`src/blocks/generators/`), toolbox, tests.
2. `npm run export-desktop`: new definitions and golden files. `b2op_test_blocks` now fails and names the
   cases whose Python differs.
3. The same generator in `src/blocks/CodegenProject.cpp` (Blockly's own blocks: `CodegenBlockly.cpp`),
   until `b2op_test_blocks` passes.

**Python → blocks** (`blocks/ToBlocks*.cpp`, parser in `python/Parser.cpp`) ports
`src/codegen/pythonToBlocks/` and `translate.ts`. Python is parsed (statements it can't read stay as
written); statements and expressions are matched against templates that the generator itself writes for
every block type with placeholders in its inputs, in the web app's registration order
(`data/generated/blocks/generators.json`, which decides between equal matches). Hats, functions, control
flow, literals and variables are built directly; what fits nothing stays in a raw Python block. The golden
files `codegen/toBlocks*.json` hold the web app's workspace for every program above, the examples and the
sources of its own tests. Templates take some 40 ms per set of scenes and remote names and are kept.

Switching a file (explorer and tab menus, the document's toolbar, the command palette) works it out on a
thread of its own (`ui/projects/ModeSwitch`). When blocks would not write the same program back, a dialog
shows both Pythons side by side before anything changes. The switch is one step of the file's undo
(`Workbench::switchMode()`), between the edits before and after it.

Generators run in JavaScript's order: write each value that has side effects (`valueToCode`,
`provideFunction`, names) into its own variable, in the order the TypeScript evaluates them. C++ leaves the
order of the operands of `+` open.

## Scenes

A scene file is `# __scene__: <scene JSON>`, a line break and the LVGL Python made from it. `scene/`
ports the web app's `src/scene/model.ts`, `geometry.ts` and `codegen.ts`; `sceneToPython()` must write the
web app's Python byte for byte. `tests/data/golden/scenes.json` (`scripts/desktop-scenes.mjs`) holds every
kind with its defaults and with every property, containers, tabs, rotation, cropped arcs, broken files and
random scenes. Widgets of kinds this version doesn't know stay in the file and make no Python.

The preview is LVGL itself: `third_party/lvgl` is the release the firmware uses (9.3.0), compiled with the
firmware's `lv_conf.h`, changed only for the PC (`third_party/lvgl_conf/lv_conf.h`, every change marked;
`node scripts/check-lvgl-conf.mjs` compares version and options with `../b2op-hub-micropython`). Update
both together with the firmware. `preview::LvglStage` owns one LVGL display per open scene and builds the
scene with the calls of the generated Python, in the same order (`preview/SceneBuilder.cpp`). Keep the
two in step. Values that would make LVGL crash or hang never reach it; where the hub would fail (a font
it lacks, an unknown icon) the call is left out and reported. LVGL's clock is ours: nothing runs while
nothing moves.

The editor (`ui/projects/scene/`) ports the web app's `SceneView.tsx`: the stage is LVGL's picture
with frames and handles drawn over it by ImGui; several widgets can be selected (Ctrl / Shift, a band),
moved (Shift: 4 px, guides to align, Alt without) and resized from any edge, also when turned. Edits are in
`scene/Edit.cpp` (outline drag and drop, palette, nudging, the clipboard as scene widget JSON, finding
widgets on the screen). The outline, the widget palette and the properties are dockable parts of each
scene tab; `SceneEditorState` keeps their arrangement for all tabs, what is hidden or locked in the
editor (never in the file); undo steps are `SnapshotHistory` (whole contents, as the web app's
`editHistory.ts`). Every change writes the header and the Python.

Also in the editor: drawing tools (line, polyline, pen, rectangle, ellipse, arc stroke), the rotate
handle (steps from the settings), line points and arc crop edges as handles, the arc's angle dial
(`SceneEditorTools.cpp`). Preview mode feeds LVGL's encoder input as the firmware does (up = next, down =
previous, centre / right = enter, left = leave editing): keyboard or the button pad below the stage; the
builder's event callbacks list what reaches `<module>.on()`. The file never changes there.

Block fields and the Scenes category of the toolbox get the project's scenes
(`FieldProviders::scenes`, `sceneRefProblem()`, `sceneFlyout()`; the blocks with their shadows come from
`toolbox.json`); "Create scene" asks for a name. Renaming a widget or a scene file lists the files
using it (`programs::findSceneUses()`): block files get the new name in their fields
(`renameSceneRefs()`, header only, the Python follows), Python files are listed by line.

Pictures (`imaging/`: stb_image with EXIF orientation, crop and smooth or sharp scaling, PNG with
stb_image_write; `scene/Images.cpp`): an upload keeps the full image in `.b2op-originals/<sha256>` and the
manifest's `sources`, and adds a PNG that fits the screen; a widget's new size or a crop (the image tab's
crop editor, `ui/projects/scene/ImageEditor`) makes the PNG again from the original. Smooth or sharp is
chosen when applying; later automatic renders are smooth, as in the web app. Pictures can be dropped from
the file manager or the explorer onto the stage or an image widget's properties.

`tests/data/pictures/scenes/*.png` are pictures of the same scenes taken by a hub
(`b2op_hardware_check <port> scenes`, which works in a folder of its own and checks that nothing else on
the hub changed). `b2op_test_preview` compares the preview with them pixel by pixel; only a spinner's
position differs.

## Remote controller

A `.remote` file (`controller.remote` by default) is a layout of controls (slider, switch, button,
joystick, text input) and indicators (display, LED, gauge) as JSON. `remote/Layout.cpp` ports the web
app's `src/remote/layout.ts`: a widget keeps its JSON as the web app holds it after reading (defaults
first, then the file's members, unknown ones kept), so a layout written again is the web app's, byte for
byte. Names and ids of controls and indicators share one space across the project's `.remote` files
(`projectSymbols()`, `symbolConflicts()`). `tests/data/golden/remote.json` (`scripts/desktop-remote.mjs`)
holds files as the web app reads and writes them, their names and conflicts, widgets made one after
another, name checks and preview values.

The editor (`ui/projects/remote/`) ports `RemoteView.tsx` in edit mode. Widgets are drawn with ImGui draw
lists in the web app's look (`RemoteWidgets.cpp`, sizes in CSS pixels at 100 %); a turned card keeps its
contents upright to the nearest quarter turn and turns the rest by moving the vertices it drew. Pointer
positions go into the turned widget's own frame (`remote::toLocal()`). The canvas follows
`bounds.ts` / `useCanvasBounds.ts`: positions may be negative, the area grows past widgets that stick out
and scrolls along when it grows on the left or top, *Fit* moves everything to the top-left corner and
zooms to show it. Moving and resizing snap to the 8 px grid; the rotate handle snaps by the rotate
settings. Several widgets (Ctrl / Shift, a band), aligning, copy and paste (`b2op-remote-widgets`
clipboard JSON, new uids, names and ids where taken) and the multi-selection are the desktop app's own
(`remote/Edit.cpp`). The palette and the properties are dockable parts with their own arrangement
(`SceneEditorState` with the remote editor's parts, `PartsDock` shared with the scene editor); undo is
the whole file per step. Nothing is written until something is edited.

Preview (`RemoteEditorLive.cpp`) shows the finished controller: controls react, indicators show
sample values, nothing is sent and nothing is written. Pointer positions go into the widget's upright
frame (`toUpright()`), where `remoteParts()` says where its track, pad, field and button are, the same
boxes the drawing uses. Focused widgets take the web app's keys; a text input gets an ImGui field over
its own (upright at the middle of a turned card). A left drag on the background pans.

While programs run, `remote::Sessions` (`Sessions.cpp`, a port of `session.ts`, owned by `MainUi`,
ticked by the main loop) follows each hub: before the editor starts a program (`Runner::beforeRun`)
it clears, defines the controls of the layouts that apply to the file the hub runs and sets their start
values with answers; a program started otherwise gets the same when it is seen running; on the end,
a stop or a lost hub it clears and goes back to edit mode; a reload keeps the values. The sending
itself is `device::RemoteSender`, a thread per session: slider and joystick changes merged about 60
times a second, other changes at once and each on its own (a quick press and release both arrive),
every value again every 250 ms, never waiting for answers. Tests run against `MockHub`
(`tests/remote/SessionsTest.cpp`).

Run mode needs no switch: the editor follows `Sessions::liveOn()` each frame. While a program with
this layout runs on a hub, the canvas shows that hub's values and program messages, and controls
set them there (`Sessions::setControl()`); edit and preview are off until it ends. With several hubs
live, buttons after the parts pick whose controller is shown; leaving one lets go of what was held
on it. Safety: when the window loses the focus or is minimised, `Sessions::releaseAll()` puts
spring-back sliders, buttons and joysticks of every live hub back to rest (`remote::restValues()`),
whether a controller is shown or not.

Blocks and the language server get the names from the layouts too: remote name fields list them
and warn about names they lack (`remoteNameProblem()`, the web app's `remote_name_warning`), the
Remote category lists a block per name and has "Create remote name…" (`ProjectUi::createRemoteName()`
adds the widget to the project's first layout, `controller.remote` when there is none), and
`LanguageUi` writes each project's `remote.pyi` with its controls as typed attributes beside the stubs.

Keyboard, gamepad and touch are desktop additions. A control's keys and gamepad inputs are set in
its properties ("Keyboard and gamepad": click a key field, press the key; gamepad buttons, axes and
sticks from lists) and kept in `remote-inputs.json` of the app's data, by layout and widget uid, never
in the `.remote` file (`remote::InputStore`). `remote::InputMapper` (`remote/Inputs.cpp`, no ImGui)
turns them into changes each frame: buttons follow their inputs, switches toggle on a press, slider
keys step and repeat while held (spring-back on release), a slider's axis or trigger moves it from its
start value towards max or min, joysticks take four keys, two of one axis, or a stick. They act in
preview and run mode, only while the controller has the focus and no text field takes the keys; a
hidden tab (`Document::hidden()`), focus elsewhere or a new mode lets go. Assigned keys are not used
by the focused widget. Gamepads come through ImGui's SDL3 backend (all of them merged, ImGui's
gamepad navigation stays off). Fingers: `MainWindow` hands SDL's finger events to `ui/Touch.h`, and
the canvas gives each finger its own control (two joysticks at once); the mouse SDL makes of a touch
is left alone there.

## Live mode

With the Live switch beside Run on (the project's `liveMode`, as in the web app), Run starts the
program on this computer instead of uploading it: `live::LiveRuns` (a port of
`src/run/live/liveRun.ts`, owned by `MainUi`, hooked in as `Runner::runLive`) begins the hub's live
session (tried again for a moment while the hub is busy), watches the hub's state, and starts an
external Python 3.10+ (`ToolLocator`, never bundled) as `python -I -u -B -X utf8 _live_main.py`.
The program runs from the project folder, which is saved first. Stdout and stderr go to the console;
a typed line goes to its `input()`.

The Python side is the web app's shims (`src/run/live/py`, exported to `data/generated/live`): the
common `_live.py` talks to a host module, `_host_pyodide.py` in the browser, `_host_pipe.py` here.
`base::Process` gives the program two more pipes (descriptors 3 and 4 on Linux, handle numbers on
Windows) for messages (`live/Bridge.h`: length, type, request number, JSON, raw bytes): hub calls
wait for their answer, a reader thread keeps the hub's state (`live/Mirror.cpp`, from the live
stream) and starts button and message callbacks in threads, as on the hub.

A run ends when the program does (the session ends with its result), when the hub ends the session
(Stop, the hub's button, hub.exit()), or when the link breaks: Python is asked to stop (SystemExit at
its next hub call or sleep) and killed with everything it started a second later. Tests:
`tests/live/` with a real Python against `MockHub`.

The program has the user's full rights on the computer; there is no sandbox. So a project that
was not made here asks once before its first live run (`live::TrustStore`, `live-trust.json` in the
app's state, by folder): New project trusts its folder, a copy takes the original's trust, a rename or
move takes it along, an import, a project from a hub and a deleted folder lose it.

More of it, as in the web app: the remote controller's controls go to the program (with every
change and every 250 ms, `remote.age_ms()`), and its messages to the indicators
(`remote::Sessions::liveControls()` and `programEvent()`); `Runner::beforeRun` still prepares the
controls; a project using `hub.net` uploads its manifest first, only it. While a project has live
mode on, a Python with the shims loaded waits for each hub (at most four, five minutes unused), so
Run starts at once. Tracebacks in the console are links: `File "…", line N` opens that place
(`ConsoleView::sourceLink`, `MainUi::openSource`, also for a hub's own `/sd/…` paths).

`tests/live/ShimsTest.cpp` runs the web app's `liveRuntime.spec.ts` programs on the pipe host. On a
real hub: `b2op_hardware_check <port|address> liverun tests/hardware/live/state.py [--stop-first]`
(also `stop.py --stop-after=2`, `error.py`); measured 2026-12-27: about 7 ms per hub call over USB,
30 ms over Bluetooth, the first output 0.3 s after Run.

## Firmware updates

**Hubs → Update hub firmware…**, a hub's menu, the connect error of too old firmware, and the offer
after connecting (newer firmware than the hub runs; Update / Remind me later / Skip this version,
kept in `updates.json` of the app's state; development builds get none) open `ui/firmware/FirmwareUi`:
board (searchable, grouped as in the web app, preselected from the hub), revision, version, "erase
everything" (off: files in the internal memory may still be overwritten; the SD card never), a
folder instead of the server, the board's preparation text, the port (a new one, as a board in its
bootloader often brings, is suggested), then progress, details, and on failure the board's bootloader
hint, a retry at 115200 baud and the log to copy.

Below it, `src/firmware` without a GUI:

| Part | |
|---|---|
| `Catalog` | port of `firmwareCatalog.ts` and `fwVersion.ts`: `https://fw.b2op.com/bin/manifest.json` (setting `firmware.catalogUrl`, or `B2OP_FW_CATALOG_URL`), search and groups, manifests |
| `Store` | downloads into the cache by version, checks `size` and `sha256` when the manifest has them (`fw_stage.py` in the firmware repository now writes them), offline from the cache or a chosen folder |
| `Esptool` | esptool as a program: `version` read first, command lines for 4 (`write_flash`, `default_reset`) and 5 (`write-flash`, `default-reset`), the chip asked and compared with the manifest, a tolerant progress parser; the exit code alone decides |
| `Updater` | the sequence: the hub lets go of the port, download, chip, writing, restart, reconnect, version compared |

`base::httpGet` / `httpDownload`: libcurl on Linux, WinHTTP on Windows; HTTPS only (and `file://`),
certificates always checked, the system's proxy, timeouts, cancel, progress. Once a day
(`updates.checkApp`, off in the .deb) the latest release on api.github.com is looked at; a notice
links to it. Neither request sends anything about the user or the hubs.

esptool comes from the settings, then from the wheels shipped in the full AppImage and on Windows
(`tools/esptool-bundle/build_wheels.py` at release time → `-DB2OP_ESPTOOL_WHEELS=…`; on first use
`unpack.py`, standard library only, unpacks the wheels that fit the user's Python into the app's
data, and `python -I run_esptool.py` runs it), then from the system (the .deb depends on `esptool`).
The wheel set for Python 3.14 on Linux: 16 wheels, 9 MB. Tests use a fake esptool (the test helper
with a `.fake.json`). On a real hub: `b2op_hardware_check <port> firmware [--write [--erase-all]]`
(without `--write` it only downloads and asks the chip; 2026-12-27: B2OP Hub v1.1.0 from
v2.7.6-dirty to v2.7.7 in 28 s).

## Documentation

The guides and the reference are those of the web app, and everything is in the package. The guides are
`src/docs/guides/` of the repository; the reference is made from the stubs when the program first needs it,
as the web app does. `tests/docs/` checks that every page is byte for byte the web app's
(`tests/data/golden/docs.json`), that all links lead somewhere, and that no page uses Markdown or HTML
that the program cannot draw.

| Part | |
|---|---|
| `StubParser`, `ApiModel`, `Rst` | The reference from the `.pyi` files and their doc comments. |
| `Pages` | Markdown of a page. Page ids are the web app's: `guide:motors`, `api:lpf2.devices#basic_motor`. |
| `Markdown` | md4c's events as blocks. All shown text is one plain text, and every block is a range in it, so selecting and copying need nothing else. |
| `Search` | Finds pages and entries by all words of a query, without regard to case and accents; the same text index for guides and reference. |
| `Examples` | Reads the example programs and works out from their code which board features they need. |
| `Library` | Reads one language on a thread of its own. |
| `ui/docs/` | `DocView` lays out and draws a page; `DocsUi` has the tabs with their history, the panel with the search, and opens help; `ExamplesUi` has the examples panel and the preview; `SetupPage` is "Check setup". |

**Help for what has the focus** (F1, `MainUi::contextHelp()`): a document answers with `Document::help()`,
a panel from the table `help.places`. The tables for blocks, toolbox categories and places are
`src/docs/blockHelp.ts` of the repository, exported into `docs.json`. A name in Python is looked up
where the language server says it is defined, without a server by its text; names nobody knows are
searched for. The page opens beside the editor the first time (`EditorHost::openBeside()`) and the
editor keeps the focus; later it stays wherever the user has put that tab.

**Examples** run without becoming a project: `Workbench::openTemporary()` keeps one in memory,
read-only, in no list and never saved, and the runner uploads it like any other project. An error's
place in the console leads to the preview. `tests/docs/ExamplesTest.cpp` pins the needed features of
every example: a new one needs a line there.

**Check setup** looks at each item on a thread of its own and changes nothing on the computer. An item
is fine, a problem with what to do about it, or not known (no hub is plugged in). A new item is one
`setup::Item` with its texts in `desktop.setup.*`; `--doctor` shows it too.

Where the two programs differ, a guide can have a part for one of them. Use it sparingly; wording that
fits both is better.

```text
::: only desktop
Text for this program.
:::
```

Many code blocks are fragments. What the language server has to know to colour one and to help with it goes in front of
it, in both languages; neither program shows it. The usual modules, a `motor`, the imports and the simple assignments of
the blocks above are there already. `port.device()` can be any device, so its type is given:

````text
::: setup
sensor: lpf2.devices.color_sensor
:::
```python
sensor = hub.ports.B.device()
```
````

A test in `tests/ui/DocViewTest.cpp` fails when a guide uses a name that the server does not know.

Links to addresses outside show the address and ask first; only `https` and `mailto` are opened.

### Pictures in guides

A guide names a picture in a paragraph of its own: `![what it shows](picture:blocks/motor-run)`. The text is
shown when the picture is missing, and is what is copied and searched. This program draws blocks live from their
source with the block editor's painter (`ui/docs/BlockPicture`), so they are sharp at every zoom. The files are in `src/docs/pictures/` of the
repository and are generated from `src/docs/pictures/sources/`; never edit them by hand:

| Pictures | Source | Files |
|---|---|---|
| `blocks/` | a Python program, turned into blocks | one per language, transparent; only the web app uses them |
| `screens/` | a scene | one |
| `app/` | a small project | one per app (`desktop`, `web`), language and theme |

```sh
npm run guide-pictures              # in the repository's root; also with `-- desktop` or `-- web`
```

It needs a `linux-debug` build and `ty`, and Chrome or Chromium for the web app. After a change to how blocks, the
scene stage or the app look, the test `guide_pictures` fails until this is run (Linux only; without `ty` it leaves out
the app itself). **Nothing checks the pictures of the web app**: run it after changing how that looks. A new
picture needs its source and, in `app/`, a few lines in `tests/guide-pictures/guidePictures.cpp` and
`scripts/guide-pictures.mjs`. `tests/docs.spec.ts` of the repository checks that all files exist and are used.

### Zoom, and Python in pages

Ctrl with the wheel, `+`, `-` or `0`, and the buttons above a page change the setting `docsZoom`, one for all pages; a page
with the focus takes these keys from the zoom of the window. A picture that gets wider than the page scrolls sideways.

`SnippetHelp` gives a code block to the language server when it is first seen: colours, help under the mouse,
Ctrl and a click or F12 for the definition, F1 for the documentation. `docs::pythonSnippets()` puts the imports and simple
assignments of the blocks above in front, since many blocks are fragments. `::: setup` sections (above) go there too.
The scenes and the controller that the guides use are written beside them. The server needs files that exist, so they
are written to `lsp/docs/` in the cache folder, named after their content. They never have diagnostics
(`LanguageService::setExample()`), and a missing server is only reported once an editor needs it.

## Python editor

Help under the mouse is a `HoverPopup`, here and in documentation pages: a window of its own with a `DocView` in it, so
that its text can be selected and copied and long help scrolls. It goes above or below the name, wherever it fits on the
window, and stays while the mouse or the keyboard is on it; Escape closes it.

| Part | |
|---|---|
| `python::tokenizeLine` | Highlighting, one line at a time with a state for strings over several lines. Colours: `data/generated/codeTheme.json`, the web app's Dark+ / Light+. |
| `lsp::Client` | One language server over stdin/stdout: a thread moves the bytes, the protocol runs on the main thread. Restarts after a crash with growing delays, at most five times in ten minutes. |
| `lsp::LanguageService` | Every Python file of every open project is open in the server (so diagnostics cover the project and imports see unsaved text), but only once it exists on disk: ty never notices a file it heard about before. Diagnostics are pulled a moment after each change. |
| `lsp::prepareStubs` | The stubs (`resources/stubs`) laid out for ty in the cache: MicroPython's own modules go into the custom typeshed, because ty never lets a search path shadow a module CPython compiles in (`time`, `math`, …). Configuration goes through `workspace/configuration`, never into the project folder. |
| `ui/editor/` | `CodeEditor` wraps ImGuiColorTextEdit (nothing else uses the library); `EditorAssist` adds completion, hover, parameter hints, go to definition (F12, Ctrl+click), references (Shift+F12) and rename (F2); find and replace with regular expressions (Ctrl+F, Ctrl+H); Problems, Outline and Search panels. |

ty is looked for like other programs (settings, bundled copy, `PATH`); version 1.x is needed. Without
it everything but the language features works, and a notice says how to install it. Before raising its
version in `cmake/LanguageServer.cmake`, run `tools/lsp-acceptance/acceptance.py ty --exe <new ty>`.

ImGuiColorTextEdit is used as upstream has it; our changes are patch files in
`third_party/patches/ImGuiColorTextEdit/`, applied to a copy in the build folder: our own colouring, hooks
for the completion list, text that comes back exactly as given (no line break added, tabs kept), and
typing that undoes as a whole, and undo steps that are handed to the undo store instead of being kept.

## Undo

`undo::Store` (`src/undo/`) holds every undo step of the program. Each view has a `Scope` of its own, and
the commands `edit.undo` / `edit.redo` act on the scope of the document or panel with the focus
(`Document::undoScope()`, `Panel::undoScope()`), so undoing in an editor never touches anything else. A
file has one scope for all its editors (`Workbench::history()`): typing, block edits, scene and remote
edits and switches between Python and blocks are steps in one order. The scope follows a renamed file and
ends with the project. Steps of the code and block editors go when their tab is closed; those of scenes
and remote controllers stay. A step may finish later (work on a hub); its scope waits meanwhile.

What is done to whole files is undone in the panel that shows them. `Workbench::fileActions()` is the scope
of the Explorer (create, import, duplicate, rename, move, delete), `projectActions()` that of the Projects
list (`src/project/FileActions.cpp`). Delete moves to the system's trash without asking (freedesktop.org
trash, Windows recycle bin), and undoing takes it out again, with the file's mode and its own undo steps.
Shift+Delete asks, deletes for good and is no step. Undoing never overwrites: when the name is taken again,
it says so and the step stays. The steps of a project's files end when the project is closed. Tests use a
trash of their own (`tests/support/main.cpp`).

Each hub has a scope for its files, `hub:<key>` (`src/ui/devices/HubFileSteps.h`): rename, move, copy, new
folder, upload, delete, restore. It survives a lost connection. The hub keeps deleted files in a trash of
its own (protocol 1.9, `HubClient::moveToTrash()` and the functions after it), on the SD card if there is
one, and drops the oldest only when it runs out of space; then their steps can no longer be undone. The
panel "Hub files" shows the trash in place of the folder. What an upload or a copy replaces goes to the
trash as well. Shift+Delete asks and deletes for good. Older firmware has no trash: deleting always asks,
and only renaming and moving can be undone. `HubClient::listFolder()` leaves the `.trash` folders out, so
nothing in the program can touch them by accident.

## Hubs

The wire format is described in `docs/source/hub/protocol.rst` of the firmware repository.

| Part | |
|---|---|
| `Transport` | Moves bytes: serial port, Bluetooth, or a simulated hub. Each has its own thread for what arrives. |
| `HubClient` | The protocol as functions that block until the hub has answered. Any thread may call them, also at the same time. |
| `Session` | A connected hub, for the main thread. `run()` does something with the `HubClient` on one of its two threads and brings the result back. Ask `has(Part::…)`, never for the model. |
| `DeviceManager` | All hubs: finding, connecting, reconnecting (`ReconnectPolicy`), and the console (`ConsoleLog`). |
| `MockHub` | Answers like the firmware, and misbehaves on request: slow, silent, damaged bytes, broken links. |

- **Bluetooth on Linux** uses BlueZ over D-Bus. libsystemd is loaded at run time, so that the program also
  starts without it.
- **Bluetooth on Windows** uses the COM interfaces of the Windows Runtime, because C++/WinRT does not work
  with MinGW. If the compiler's headers are too old, CMake warns and builds without Bluetooth.
- **DTR and RTS** are both switched on, never one after the other: boards with a USB-serial converter reset
  when only RTS is on.
- A Bluetooth value has at most 512 bytes, whatever the packet size. Linux also takes more, Windows drops it.

The unit tests use simulated hubs. For a real one there are the hardware tests in `src/hwtest/`: *Devices*
panel → menu of a hub → *Run hardware tests…*, or `b2op_hardware_check`, which prints the same results. They
try the whole protocol and the Python modules on the hub, measure speeds, and skip what a board does not
have. They write to the folder `b2op-test` on the hub, delete it again, and restart the user's program.

`python.names` compares the names of `hub`, `lpf2`, `machine` and `remote` on the hub with the stubs of the
app. A name that a board lacks is fine when its docstring says "Missing on ...". Firmware older or newer than
the stubs fails this test.

```sh
build/linux-debug/bin/b2op_hardware_check                             # lists ports and hubs nearby
build/linux-debug/bin/b2op_hardware_check /dev/ttyACM0                # or COM3, or a Bluetooth address
build/linux-debug/bin/b2op_hardware_check /dev/ttyACM0 --interactive  # asks you to press, look, plug in
build/linux-debug/bin/b2op_hardware_check /dev/ttyACM0 --restart      # also disconnects and restarts it
build/linux-debug/bin/b2op_hardware_check /dev/ttyACM0 --only=files,screen.video  # groups or single tests
build/linux-debug/bin/b2op_hardware_check /dev/ttyACM0 live 1800      # 30 minutes of live values
build/linux-debug/bin/b2op_hardware_check /dev/ttyACM0 return 60      # unplug it and plug it in again
```

A new test is a function in one of the `*Tests.cpp` files there, an entry in the table at its end, and a name
in `desktop.hwTests` of the catalogs. It works with a `Context`: `need()` for what must succeed, `check()` for
what must be true, `python()` and `checkProgram()` for code on the hub, `confirm()` and `waitForUser()` for the
person next to it. Motors and pins may only be used by tests with `.user = true`. Each test can be run again by
itself, so one that needs what another has prepared names it with `.after`. When the hub restarts or the
link breaks during a test, that test has failed and the others go on.

Not covered: turning the hub off, USB drive mode, port expanders, and connections to other LEGO hubs or apps.

Run `b2op_test_device` with `-DB2OP_SANITIZE=thread` after changes to threads.

## Rules worth knowing

- **Version:** `package.json` in the repository root, for both apps. Change it with
  `npm version <version> --no-git-tag-version`, which also updates `data/generated/`.
- **Data from the web app:** what exists only as TypeScript is exported with
  `npm run export-desktop` and committed, so that building needs no Node.js. CI fails when it is
  out of date. Stubs, guides and examples are installed directly from `src/` and `public/`.
- **Texts:** never in the code. They come from the web app's catalogs with `tr("key")`; texts that
  only this app shows are in `src/i18n/locales/<language>/desktop.ts`. A test finds missing keys.
- **Errors:** functions that can fail return `base::Result<T>`. The error carries a translation key
  for the user and a technical detail for the log.
- **Threads:** application state belongs to the main thread. Others hand work over with
  `base::MainQueue`.
- **Paths and text:** text is UTF-8 in `std::string`, paths are `std::filesystem::path`. Convert
  only with `pathToUtf8()` and `pathFromUtf8()`.
- **External programs** are started with `base::Process`, never through a shell.
- **Compilers:** GCC 12, MSVC and MinGW-w64 all have to work. `std::format` and `std::print` are
  missing from GCC 12; use `{fmt}`.
