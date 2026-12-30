# Architecture Overview — B2OP-Hub-blocks

B2OP-Hub-blocks is a browser-based IDE for programming B2OP Hub (ESP32-S3) microcontrollers. Users build programs visually with Blockly blocks or write Python directly in Monaco Editor. The app generates MicroPython source, uploads it to the hub over BLE or USB, and streams program output back to the console — all without a native install.

---

## Three-layer model

```
┌──────────────────────────────────────────────────┐
│  UI & blocks layer                               │
│  React 19 · Blockly · Monaco · Zustand           │
├──────────────────────────────────────────────────┤
│  Codegen & project layer                         │
│  Python generator · Python↔Blocks · auto-save   │
├──────────────────────────────────────────────────┤
│  Device layer                                    │
│  HubProtocol · BLE NUS · USB CDC                 │
└──────────────────────────────────────────────────┘
```

### UI & blocks layer (`src/ui/`, `src/blocks/`)

`src/ui/` is grouped by feature, one flat folder each:

| Folder | Contents |
|---|---|
| `components/` | Shared presentational components, one `Name.tsx` + `Name.module.css` each: `Button`, `IconButton`, `ModeToggle`, `ZoomControls`, `Toolbar`, `PaletteGroup`, the property fields (`Field`, `TextField`, `NumberField`, `SelectField`, `CheckField`, `ColorField`, `TextAreaField`, `PropertyPanel`), `Modal`, `PanelHeader`, `SectionTitle`, `ListRow`, `EmptyNote`, `InlineInput`, `Callout`, `FileLoadError`, `ResizeHandle`, `ContextMenu` (+ `menuStore.ts`), `ErrorBoundary`. Styled with CSS modules that read the palette as `var(--p-…)` variables (published on `<html>` by `useApplyPaletteVars()` in `theme.ts`). |
| `hooks/` | Shared hooks: `useCanvasView` (pan / zoom), `useWidgetDrag` (move / resize on a canvas), `useResizeDrag`, `useCompactLevel`, `useInlineRename`, `useDeviceAvailability`. |
| `workspace/` | Editor area: `Workspace`, `TabBar` / `EditorTab`, `RunToolbar` (Run ▾ · Reload · Stop · Upload and the Run target, right end of the tab bar, `data-autoreload-ignore`), `ExtraTabView` (docs / example tabs), `Drawer`, `TransferOverlay` (one progress row per device), `NoFileOpen`. There is no top bar: Settings is the gear at the bottom of the `ActivityBar`. |
| `run/` | `HubsDialog` (Hubs & device dialog of the active project: which file each hub runs, project board, per-file boards). |
| `editor/` | `BlocklyView` (scratch-blocks), `MonacoView` + `useLspClient` + `pythonLanguage`, `modeSwitch` (Blocks ↔ Python dialogs). |
| `scene/`, `remote/` | The scene and remote controller editors (see below). |
| `sidebar/` | `Sidebar`, `ActivityBar` and the tabs: Explorer, Projects, **Devices** (Connect, connected devices — click = active device, ▶ / ■ per row, each row's file chip picks the file the hub runs in the active project; context menu: rename, file, firmware, disconnect — then the project's bound hubs that aren't connected, files of old roles waiting for a hub, and devices seen before), **Inspector** (device selector following the active device or pinned; *Live* = `DevicePanel`, *Files* = `DeviceFilesPanel`), Docs, Examples. `editorSettings.migrateSidebarTabs()` maps the old `sdcard` / `device` tab ids onto the Inspector. |
| `settings/` | `SettingsModal`, one component per section, settings-only form fields. |
| `dialog/` | Promise-based dialogs (`showAlert`, `showConfirm`, `showPrompt`, …) and `DialogHost`. |
| `actions/` | User flows shared by several views (new / import / delete projects and files, device → project, `devices.tsx` connect menu / rename / device menu, `hubs.tsx` hub ↔ file bindings, examples). |
| `device/`, `console/`, `firmware/`, `docs/` | Device panel (live readings of one device, polled only while inspected), REPL console (lines tagged per device, header filter; the REPL talks to the filtered or active device), firmware update prompt (once per device connect) / page, `DocPage`. |

Feature files keep inline styles built from `usePalette()`; shared look lives in `components/`.

- **Blocks** — definitions in `src/blocks/defs/` (one file per category), Python generators in `src/blocks/generators/`, toolbox in `src/blocks/toolbox.ts`.
- **State** (`src/state/store/`) — single Zustand store `useApp`, composed from slices (`projectsSlice`, `filesSlice`, `devicesSlice`, `targetsSlice`, `uiSlice`, `settingsSlice`). Pure project operations it uses live in `src/project/ops.ts`.
  - `devicesSlice`: one `DeviceSession` per connected device (`devices[key]`, `deviceOrder`, `activeDeviceKey`): its `DeviceHandle`, running flag, live readings, transfer progress / cancel, available firmware; plus the console (entries tagged with `deviceKey`) and `knownDevices` (persisted, for reconnecting). `deviceSelectors.ts`: `sessionList`, `activeSession`, `anyRunning`, `deviceLabel`.
  - `targetsSlice`: per-browser upload records (`b2op.upload.<project>` → device key → path → hash). Not in the project: it travels to other computers and hubs. (Old `b2op.roleBind.<project>` keys are only read by `project/legacyRoles.ts` when migrating roles.)
  - Selectors that return arrays / objects use `useShallow` (Zustand 5 re-renders forever on a fresh object per call).

### Codegen, project & settings (`src/codegen/`, `src/project/`, `src/settings/`, `src/run/`)

- **`codegen/pythonGen.ts`** — Blockly Python generator. Produces MicroPython from the workspace block tree. Device blocks use typed firmware handles (`motor_a = hub.ports.A.device(devices.encoder_motor)`) that do nothing while the wrong device is plugged in — see [PROGRAM_MODEL.md](PROGRAM_MODEL.md#device-handles).
- **`codegen/pythonToBlocks/`** — reverse direction: translates Python source back into a block workspace when the user switches modes (`parser.ts` / `ast.ts` Python-subset parser, `templates.ts` patterns derived from the block generators, `match.ts` structural matcher, `translate.ts` control flow / hats / procedures / scope, `index.ts` entry + preamble repair). Loaded lazily (it needs Blockly). See [PROGRAM_MODEL.md](PROGRAM_MODEL.md#python--blocks). `codegen/translate.ts` wraps both directions for the mode switch.
- **`project/format.ts`** — project schema (format string `"b2op-hub-blocks"`, semver `"2.0.0"`), multi-file projects and the blocks header codec. `MultiFileProject.hubs` binds hubs to files (`{ chipId, entry, name? }`: "the hub 3C84… runs a.py"; `project/hubBindings.ts`); bindings, `settings.fileBoards` and controller layouts follow renames of their file. Projects before 2.12 had roles with per-browser bindings: `legacyRoles.ts` turns them into bindings, or into `unassigned` entries when this browser didn't know the hub. `run/hubNames.ts` keeps each binding's `name` in step with the hub's friendly name. `paths.ts`, `ops.ts` (pure edits), `storage.ts` (projects in `localStorage` + the index, which also remembers the open project wherever it lives).
- **Project storage** (`project/serialize.ts`, `project/backends/`) — a project lives in one of four places (`ProjectMeta.source`): this browser (`local`), a guest session (`memory`, `backends/guest.ts`: sessionStorage flag, nothing persisted, page reloads to switch), a project folder on disk (`folder`) or a subfolder of a workspace folder (`workspace`).
  - `serialize.ts` is the one file layout for zip export (`zip.ts`), folders on disk and the hub copy: the project files as they are, `b2op-project.json` (manifest v2: `id`, `title`, `targets`, `modes`, `folders`, `settings`, `sources`; v1 zip manifests still read) and `.b2op-originals/<sha256>` (left out on the hub).
  - `backends/folder.ts` reads / writes a folder through the File System Access API: writes only files whose content changed since the last read / write, deletes only files it wrote itself (never `.git` & co.), skips hidden folders / `__pycache__` when reading, and remembers modification times (`diskChanged`) so the App's focus handler can reload the open project or ask on a conflict. Images go into the content-addressed asset store on read, so the editors don't care where a project lives.
  - `backends/handles.ts` keeps opened folder handles in IndexedDB (`b2op-handles`; memory in guest sessions); the browser asks for permission again each session (Projects tab → Reconnect).
  - `backends/repo.ts` routes load / save / remove by source; disk writes are queued and coalesced per project (`flushSaves`). A folder project's id is its manifest id, else a path-based `fs:<root>/<dir>` (also when a copied folder repeats another's id); the listed id wins and is written back.
  - Store: `projectsSlice` (`switchProject`, `importProject(p, activate, target)`, `deleteProject`, `duplicateProject` are async; `getProject` is sync for the open / browser / guest projects, `loadAnyProject` reads from anywhere; `checkDiskChanges` / `reloadFromDisk` / `overwriteDisk`; `freezeStorage` before a reload) and `foldersSlice` (`folderRoots` with status ready / permission / loading / error, `restoreRoots`, `addRoot`, `reconnectRoot`, `refreshRoot`, `forgetRoot`).
  - Moving: `moveProjectTo(id, workspace, copy?)` writes the project into a new workspace subfolder (keeping its id, so upload records follow), then removes the original (a project folder opened on its own only leaves the list); `copy` imports it with a new id. The Projects tab drags project rows onto workspace sections (drop = move, Ctrl / Alt = copy) and has *Move / Copy to workspace* menu items.
  - UI: `ProjectsTab` groups projects by place; `ui/actions/storage.tsx` holds the flows (open workspace / project folder, save to a folder, copy to browser / workspace, open from hub, guest session, Clear my data — also in Settings → General → Privacy).
- **`settings/`** — global editor settings (`editorSettings.ts`: Monaco, sidebar, auto-reload, LSP mode; `mergeEditorSettings()` keeps old saves forward-compatible) and their persistence (`storage.ts`, also the sidebar layout).
- **`run/`** — everything targets devices by key, several in parallel:
  - `connections.ts` — `connect(request)` (driver registry → handle → session; events wired into that session; the same hub twice is refused), `disconnect`, `stop`, `rename` (naming facet), `reconnect(known)` (an already permitted BLE device / serial port when the browser exposes it, else the chooser filtered by the hub's name).
  - `runPlan.ts` — what Run does: every connected bound hub runs its file; when none is connected, `main.py` on the active device (or the only one connected, else ask).
  - `deviceSync.ts` — per-device upload (`syncProject(project, device)`, all project files go to every device that runs it, plus `b2op-project.json` without original images, so *Open from hub* — `listHubProjects` / `loadDeviceDirAsProject` — gets modes, folders and hub bindings back; the firmware reads `hubs` there to find the file it runs) and run (`runProject`, `runOnDevice`, `runOnAllDevices`, `runProjectFile`, `runDevicePath`), per-device Reload target (`lastRunOf`), `reloadProject` / `stopProject` (every device running the active project), `isFileUnsynced(project, file, devices)`.
  - `autoReload.ts` — reloads every device running the active project.
- **`utils/`** — `sanitize.ts`, `download.ts` (browser downloads / file pickers), `format.ts` (sizes, speeds).

### Device layer (`src/device/`)

- **`HubProtocol`** (`src/device/protocol/`) — frame-based command protocol over a raw byte pipe. Sends `UPLOAD`, `RUN`, `STOP`, `READ`, `PING`. Parses `OK`, `ERR`, `DATA`, `OUT`, `STDERR` replies. Queues UPLOAD / READ / CP one at a time (the hub runs one stream per link and answers others with ERR `"busy"`); frames flagged `ECHO` (BLE traffic the hub copies to USB) go to the echo sink, not to request waiters. Split into `ids` (the numbers, generated by `npm run sync-fw`), `constants`, `version`, `framing`, `frameParser` (shared with the mock hub), `remote` (REMOTE codec), `types`, `payloads`, `paths` and `hubProtocol` (the client class); `index.ts` re-exports all of it. See [HUB_PROTOCOL.md](HUB_PROTOCOL.md) for how the app uses the protocol.
- **Drivers** (`src/device/drivers/`) — device-type layer above the protocol. A `DeviceDriver` knows how to find a device (BLE / serial chooser filters) and `open()`s a connected transport into a `DeviceHandle`: identity (friendly name, chip id, model) plus optional capability facets — `program`, `files`, `live`, `remote`, `naming`, `firmware`, `echo`. A facet exists exactly when the device supports it, and UI / run code check facets, not device types, so other B2OP boards, other protocols and accessory devices (live data only) are added as drivers. `registry.ts` merges every driver's chooser filters, connects, then picks the driver (specific ones first, catch-all last); `connectDevice()` is the entry point. Device events (output, program start / end, remote, echo, link drop) go to one `DeviceListeners` set given to `open()` (by `run/connections.ts`). `deviceKey()` keys a device by chip id (else transport id); `displayLabel()` adds chip digits when names clash. Only `b2opHub.ts` exists today: an adapter over `DeviceClient`. App code uses the facets only.
- **Board profiles** (`src/device/boards.ts`) — ports, buttons and live sections per hardware model (`profileFor(model, revision)`); the Device panel renders from the handle's profile and live facet.
- **`deviceClient.ts`** — higher-level client: connects a transport, negotiates firmware version, drives the upload-then-run sequence, routes console frames to registered sinks. App state is passed in as callbacks (`DeviceClientOptions`), so this layer doesn't import the store.
- **Transports** (`src/device/transport/`) — pluggable byte pipes:
  - `ble.ts` — Web Bluetooth, Nordic UART Service (NUS).
  - `serial.ts` — Web Serial API, USB CDC.
- **Mock hub** (`src/device/sim/`) — in-browser simulated hub (tests and the "Mock" connect option).
- **`fwVersion.ts`** — firmware version string parsing and feature-flag negotiation.

---

## Data flow — run a program

```
Run (tab bar)
   │
   ▼
runPlan.resolveRunPlan(project)  ── connected bound hubs → their files
   │                                 none → main.py on the active device
   ▼  for each { device, entry }, in parallel
syncProject(project, device)     ── UPLOAD changed files to /sd/<project>/ (per-device upload record)
   │
beforeRun hook (remote controller: DEFINE + SET that device's controls)
   │
handle.program.runFile(/sd/<project>/<entry>)
   │
   ├─ STDOUT / STDERR → console, tagged with the device
   └─ PROG_END → session.running = false (Reload runs lastRunOf(device) again)
```

---

## LSP subsystem (`src/lsp/`)

Two modes, identical wire format (JSON-RPC over a message channel):

| Mode | Transport | Server | Type inference |
|---|---|---|---|
| `worker` (default) | Web Worker | `browser-basedpyright` — Pyright in the browser | Yes |
| `remote` | WebSocket | `docs/lsp-server/` Node.js bridge → real Pyright | Yes — full type checking |

The client (`lspClient.ts`) is custom — it deliberately avoids `monaco-languageclient` to prevent being forced onto `@codingame/monaco-vscode-editor-api` instead of the standard `monaco-editor` package.

Stubs (`src/lsp/stubs/files/`) are copies from the firmware repo (`../b2op-hub-micropython`) and cover `hub`, `lpf2`, `machine`, `remote`, `lvgl`, and MicroPython's standard library (`remote.pyi` gets the project's controls appended at runtime, see *Remote controller*). `npm run sync-fw` makes them; never edit them here. The firmware repo is the source of the hub's Python API: hand-written stubs checked against the C++ bindings, enums generated from the C++ headers. Copies of names inside the editor (block colours, live mode's Python modules, module titles) are compared with the stubs in `tests/apiCopies.spec.ts`.

Boards without an SD card keep one project in `/`, next to the files the firmware build puts on the flash file system. `src/device/firmwareFs.json` lists those files (generated from the firmware repo's `ports/b2op/fs/` by `npm run sync-fw`; re-run when that folder changes). Replacing the project on such a board, or loading its root as a project, leaves them alone.

The firmware updater (Devices tab header, device menu, update prompts) installs builds from the firmware server with esp-web-tools. `src/device/firmwareCatalog.ts` fetches the catalog `https://fw.b2op.com/bin/manifest.json` (`VITE_FW_CATALOG_URL` overrides it) on first use — the update page (loading / retry states via `useFirmwareCatalog()`), the post-connect update check (`FirmwareFacet.latestVersion()` is async; `connections.ts` `checkFirmware()` patches the session's `latestFw` and queues the prompt when it resolves) or a refused handshake. The catalog maps HELLO board name → revision → latest version, absolute manifest URL, `versions` (every hosted version), `folder` (firmware board folder), optional `description` / `prepare` / `bootHint` texts, `category` and `aliases`; the updater's board / revision lists show its entries. The firmware repo publishes it with the images (`tools/fw_deploy.sh`, served as `fw.b2op.com/bin/<board folder>/<version>/`); all its texts come from each board's `board.json` there, so nothing about hosted firmware lives in this repo. A failed fetch leaves the catalog empty (no update prompts) and the next use retries.

---

## Remote controller (`src/remote/`, `src/ui/remote/`)

Live controls for user programs over the REMOTE protocol kind (hub ≥ 1.2, see [HUB_PROTOCOL.md](HUB_PROTOCOL.md)).

- **Layout file.** A project has one remote controller, `controller.remote` (`DEFAULT_REMOTE_FILE`), opened from the explorer menu and created on first use. It is an ordinary project file (uploaded with the project — the project travels with the hub). The code treats layouts as a list (`projectSymbols(files)` reads every `*.remote`), so more can be added later. Format: `{ format: "b2op-remote", version: 1, widgets: Widget[], files?: string[] }` (`layout.ts`; `files` = hubs running one of these files get this controller, none = every hub, `layoutAppliesTo()`); each widget has a name, a protocol id, position / size on an 8 px grid and kind options.
- **Symbols.** Controls (slider int/float, switch / button bool, text input str, joystick → `name_x` / `name_y` ints) are host → hub values read as `remote.<name>`. Indicators (display, LED, gauge) show program messages (`remote.create_message(id, name, type)` + `remote.send(id, v)`), matched **by name**. Controls and indicators are separate id spaces; names / ids must be unique among the layouts one hub gets (`symbolConflicts`).
- **Registry** (`registry.ts`, synced from the store by `sync.ts`) holds the current symbols for code that can't import the store: block fields, generators, the LSP stub.
- **Canvas** (`RemoteView` + `hooks/useCanvasView.ts`, `useCanvasBounds.ts`): widget positions may be negative. The scroll area is the home view (0,0 + visible size / zoom), grown by a fixed margin past any committed widget that sticks out (no auto-scroll while dragging); when it grows left / up the scroll position moves with it so nothing jumps. Content is a scaled stage (`scale(zoom) translate(-left, -top)`). Pan (middle-drag, Space + drag, two-finger touch, styled scrollbars) only scrolls; the plain / Shift wheel is swallowed; zoom (Ctrl + wheel / pinch, Ctrl + − 0, toolbar, Fit — Fit also trims: it shifts every widget so the group starts at the margin, saved to the layout, and zooms down-rounded so nothing sticks out) keeps the point under the pointer in place and is stored per browser (`b2op.remoteZoom.<project>.<file>`). In run / preview, a two-finger pan starts only if neither finger is on a control, so two controls can be used at once.
- **Preview mode** (`RemoteView` state only): same look as run mode (name only, no ids / kinds), controls change local values, indicators show `previewIndicatorValue()` samples; nothing touches the device.
- **Run mode** (`session.ts`, outside React so other tabs don't stop it), **one session per device** (`useRemoteSession().devices[key]`: phase, values, program messages, live layouts): CLEAR → DEFINE the controls of the layouts that apply to the file that device runs → SET start values (acknowledged) → upload changed files + run its entry. Names / ids must be unique among the layouts one device gets. `RemoteView` shows a device switcher when a layout is live on several devices. Then changed controls go out as NO_ACK SETs (sliders / joysticks merged per animation frame, buttons immediately) and every value is resent every 250 ms (repairs SETs the hub dropped as reordered, keeps `remote.age_ms()` fresh). Back to edit mode = STOP + CLEAR; a program that ends by itself (or a disconnect) also returns to edit mode. Program messages are collected per device for the whole connection (`applyRemoteEvent(key, ev)`, wired by `run/connections.ts`); `remoteDeviceGone(key)` drops a disconnected device's session.
- **Blocks.** The *Remote* toolbox category is dynamic (`remoteFlyout()`): a "Create remote name…" button (adds a widget to the layout), `remote [name]` reporters for controls and `set indicator [name] to (v)` for indicators. `FieldRemoteName` keeps names the layout doesn't define (shown as "name (not defined)" with a warning). The generator emits `remote.create_message(...)` for every indicator used, with id / type from the layout, and wraps values in `int()` / `str()` where the hub needs it. Blocks naming a control / indicator the layout doesn't define (deleted, or not created yet) emit no remote code: reporters become `0` / `False` / `''`, set blocks a `pass` comment. `pythonToBlocks` reads them back.
- **Python stubs.** `remoteStubText()` appends one typed attribute per control to the firmware's `remote.pyi`; `attachRemoteStub()` pushes it to the language server as an open virtual document (`LspService.setVirtualFile`) at the stub path, updated whenever the layout changes.


## Messages between hubs (`hub.net`)

Hubs talk to each other over ESP-NOW themselves (firmware `hub.net`, protocol 1.6, board feature `net`); the editor is not in the message path, it only logs.

- **Blocks** (`blocks/defs/net.ts`, `generators/net.ts`, *Messages* toolbox category, every block needs feature `net`): `send message [name] (with value) to [hub]`, the `when I receive message [name]` hat (written by `workspaceToPython` as `@hub.net.on(name)` + `def _on_msg_<name>(msg_value, msg_sender)`; the `message value` / `sender hub` reporters are those parameters), `message received?`, `last value of`, `wait for message`, `message came within … ms?`, `this hub's name`. `FieldHubName` lists the project's and the connected hubs' names (`blocks/netHubs.ts`, synced by `run/hubNames.ts`) and keeps any name; for Python → Blocks it is marked `templateEmptyOrText` (one template without `to=`, one capturing the name). `pythonToBlocks` turns `@hub.net.on("x")` functions with exactly `(msg_value, msg_sender)` into the hat (`netHats`).
- **Console.** The unsolicited NET frame (0x36, `device/protocol/net.ts`) reaches `DeviceListeners.onNet`; `run/connections.ts` logs `[message → Bolt: go = 5]` / `[message ← Rex: done]` on that device's console.

---

## Key design decisions

**No REPL.** The firmware disables `micropython.kbd_intr(-1)` at boot, so control bytes on stdin belong to HubProtocol — not the REPL. Every program must be uploaded. This enables binary-safe uploads and reliable streaming output.

**Custom LSP client.** Using `monaco-languageclient` would require swapping `monaco-editor` for `@codingame/monaco-vscode-editor-api`, which is a heavy dependency with its own versioning constraints. The custom client in `lspClient.ts` exposes the same Monaco providers with no extra deps.

**Stub-parser for in-browser completions.** A full Pyright instance is too heavy to run reliably in a browser worker. A regex-based `.pyi` parser (`stubParser.ts`) builds a flat symbol table from the vendored stubs — cheap enough to rebuild on every document change, good enough for the subset of stubs the project uses.

**Single Zustand store.** All transient state (connection, project, settings, console output) lives in one store. Components subscribe to slices; no prop drilling, no context pyramids.

---

## Further reading

| Document | What it covers |
|---|---|
| [PROGRAM_MODEL.md](PROGRAM_MODEL.md) | How programs execute on the hub, block categories, Hub Python API reference |
| [HUB_PROTOCOL.md](HUB_PROTOCOL.md) | How the app uses the hub protocol, where its numbers come from |
| [PYTHON_EDITOR_LSP.md](PYTHON_EDITOR_LSP.md) | LSP pipeline, file map, how to extend completions, known limits |
| [I18N.md](I18N.md) | UI translations: i18next setup, writing translatable code, adding a language |
| [ROADMAP.md](ROADMAP.md) | Deferred features: LVGL blocks, advanced hub/motor, backend, scratch-blocks migration |
| [lsp-server/README.md](lsp-server/README.md) | Running the optional remote Pyright server |

## Scenes (`src/scene/`, `src/ui/scene/`)

Screen layouts for the hub's 160 × 128 LCD, edited visually and used as Python modules.

- **File format.** A scene is an ordinary `<module>.py` project file whose first line is `# __scene__: <SceneDoc JSON>` (`SCENE_HEADER_PREFIX`), followed by the Python module generated from it (`sceneToPython`, `codegen.ts`). Detection is by that header (`isSceneFile`), not by `FileMode`; the file stays `mode: "python"`, the header switch is disabled and the store's file content is the only copy (every edit = `updateFile(withSceneHeader(doc, sceneToPython(doc, module)))`). The file uploads with the project like any other. `SceneDoc = { format: "b2op-scene", version: 1, bg, widgets: SceneWidget[] }`; widgets are flat with a `parent` uid (+ `tab` for tab views) and kind-specific optional props (`model.ts`).
- **Generated module.** Only imports `lvgl`. At import it builds a hidden, full-screen `root = lv.obj(lv.screen_active())`, an `lv.group` and one module global per widget (plus helpers such as `button0_label`, `list0_buttons`, `chart0_series`, `tabview0_tabs`). `show()` hides every other child of the active screen, unhides `root`, makes the scene's group the default (`group.set_default()`) and focuses its first visible widget if nothing has focus (LVGL can't focus a widget under the hidden `root`, so the group starts unfocused); `on(name, cb)`, `set_items`, `selected_index`, `selected_text`, `set_qr` complete the API. `set_qr` sizes the QR canvas to exactly modules × scale (`qrLayout` mirrors LVGL's version choice): LVGL centres with a rounded-down margin, so any other size leaves a light row / column right and bottom. Widgets on a non-shown scene stay valid, and the firmware's screen clean between runs frees everything.
- **Buttons.** The firmware (`ports/b2op/hub/Lcd.cpp`) registers the hub buttons as an LVGL encoder indev that follows `lv_group_get_default()` (up/down = RIGHT/LEFT keys → next/previous focus, increase/decrease while editing; newer firmware also focuses the first visible widget of an unfocused group, center & right = ENTER, left = ESC + leave edit mode); `Runner` resets it to an empty base group around each run. Older firmware has no indev: scenes still draw, the buttons just don't move the focus.
- **Registry / sync.** `registry.ts` (store-free) holds `{module, fileId, path, widgets:[{name, kind}]}` per scene; `sync.ts` keeps it in step with the store.
- **Language server.** Every project `.py` / `.pyi` is mirrored to pyright at `file:///workspace/<path>` (`lsp/projectFiles.ts` → `LspService.setProjectFiles`): `pyright/createFile` puts it on the worker's file system (import resolution only sees files there — a plain `didOpen` is not enough), then it stays open as a virtual document with the store's text. The editor opens the active file at that same URI and takes the document over while it's open. So `import menu` resolves to the real scene module, as does any other sibling import.
- **Editor** (`SceneView.tsx`, with `SceneCanvas`, `Outline`, `WidgetProperties`, `sceneOps.ts` and `preview.ts`): outline tree, palette, a stage drawn at `BASE` × zoom with `useCanvasView` for pan / zoom, 1 px drag / resize (Shift = 4 px), properties, a read-only Python drawer, and a Preview mode that simulates the button focus order / edit mode / events on a local copy. `widgets.tsx` draws HTML/SVG look-alikes of the LVGL default (light) theme.
- **Blocks** (`blocks/defs/scene.ts`, `generators/scene.ts`): dynamic *Scenes* category (`sceneFlyout()`), `FieldSceneRef` (scene or `module.widget`, filtered by kind, keeps undefined values with a warning). Generators emit `import <module>` (and `import lvgl as lv`, so loops get `lv.timer_handler()`) and kind-specific LVGL calls. The `scene_on_event` hat is emitted by `workspaceToPython` as `def _on_<module>_<widget>(…)` + `<module>.on("<widget>", …)`; scene module names are added to the generator's reserved words. Blocks naming a deleted / not yet created scene or widget emit no import and no call (a `pass` comment, or a default value for reporters); event hats for them are dropped.
