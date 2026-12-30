# Python Editor — LSP Integration

Read this before touching any file under `src/lsp/` or `docs/lsp-server/`.

The Python editor runs in two modes, both using the same JSON-RPC wire format:

- **Worker mode** (default) — Pyright (`browser-basedpyright`) in a Web Worker inside the browser. Offline, no setup, with type checking.
- **Remote mode** — connects to a Node.js bridge (`docs/lsp-server/`) that spawns a real `pyright-langserver` process. Full type checking: return-type mismatches, unbound names, unreachable code. Requires running the server locally.

The LSP client is agnostic — same requests, same Monaco providers, only the transport differs.

---

## Pipeline

```text
┌───────────────────────────────────────────────────────────────────────────┐
│  MonacoView.tsx     ← @monaco-editor/react instance                       │
│    │                                                                       │
│    │ onMount → (monacoNs, model)                                          │
│    ▼                                                                       │
│  useLspClient(monacoNs, model)     hook, gated by settings.lspMode         │
│    │                                                                       │
│    ▼                                                                       │
│  startLspClient(...)                registers Monaco providers,            │
│    │                                sends LSP requests over Transport      │
│    ▼                                                                       │
│  Transport (worker | ws)            raw JSON-RPC pipe, no framing          │
│    │                                                                       │
│    ├─── worker ─────────► browser-basedpyright   Pyright in a Web Worker   │
│    │                         │                                             │
│    │                         └── reads src/lsp/stubs/files/**              │
│    │                                                                       │
│    └─── ws ─────────────► docs/lsp-server/index.js   framing bridge        │
│                              │                                             │
│                              └── spawns `pyright-langserver --stdio`       │
│                                     using the same stubs directory        │
└───────────────────────────────────────────────────────────────────────────┘
```

---

## File map

| Path | Role |
| --- | --- |
| [src/ui/editor/MonacoView.tsx](../src/ui/editor/MonacoView.tsx) | Editor host. Grabs Monaco namespace + model on mount, gates LSP on `language === "python" && !readOnly`. |
| [src/ui/editor/useLspClient.ts](../src/ui/editor/useLspClient.ts) | React hook. Watches `settings.lspMode` + `lspRemoteUrl`, creates/tears down transport + client. |
| [src/lsp/lspClient.ts](../src/lsp/lspClient.ts) | Custom LSP client. Handshake, JSON-RPC bookkeeping, Monaco completion/hover/signature providers, diagnostics → markers. Deliberately does not use `monaco-languageclient` — that library requires swapping monaco-editor for `@codingame/monaco-vscode-editor-api`. |
| [src/lsp/transport.ts](../src/lsp/transport.ts) | Two Transport factories: `createWorkerTransport()` (Web Worker) and `createWsTransport(url)` (WebSocket). Both expose the same `send / onMessage / onClose / dispose` shape. Wire format = one JSON object per message, no `Content-Length` framing. |
| [src/lsp/projectFiles.ts](../src/lsp/projectFiles.ts) | Mirrors project and example files into the LSP so imports between project files resolve. |
| `browser-basedpyright` (npm) | In-browser Pyright, started as a Web Worker by `createWorkerTransport()`. |
| [src/docs/stubParser.ts](../src/docs/stubParser.ts) | `.pyi` parser used by the Docs tab (`src/docs/apiModel.ts`), not by the LSP. |
| [src/lsp/stubs/index.ts](../src/lsp/stubs/index.ts) | The `hub`, `lpf2` and `remote` stubs as text for the main thread (API reference, the project's `remote.pyi`). The language server gets the full set from [scripts/vite-pyright.ts](../scripts/vite-pyright.ts). |
| [src/lsp/stubs/files/](../src/lsp/stubs/files/) | Copies from the firmware repo (`../b2op-hub-micropython`), made by `npm run sync-fw`. Never edit them. [source.json](../src/lsp/stubs/source.json) has the commits they came from. |
| `files/hub/`, `files/machine.pyi`, `files/remote.pyi`, `files/bluetooth.pyi` | From `stubs/` there. |
| `files/lpf2/` | From its submodule `modules/Lpf2/stubs/lpf2/`. |
| `files/lvgl.pyi` | From `stubs/` there, generated from the LVGL headers. |
| `files/typings/` | MicroPython's standard library and `esp32`, `network`, …: the PyPI package `micropython-esp32-stubs`, installed in the firmware repo's git-ignored `typings/`. |
| `files/icons/`, `files/lib/`, `files/ports_view.py` | Python files the firmware puts on the hub (`ports/b2op/fs/`), so that importing them works. |
| [src/settings/editorSettings.ts](../src/settings/editorSettings.ts) | `lspMode: "off" \| "worker" \| "remote"` + `lspRemoteUrl` in the global `EditorSettings`; `mergeEditorSettings()` fills new fields into older saves. |
| [src/settings/storage.ts](../src/settings/storage.ts) | Loads / saves the editor settings in `localStorage`. |
| [src/ui/settings/LspSection.tsx](../src/ui/settings/LspSection.tsx) | User-facing controls: mode dropdown + remote URL input. |
| [vite.config.ts](../vite.config.ts) | `worker: { format: 'es' }` so the Pyright worker bundles as an ES module. |
| [docs/lsp-server/index.js](lsp-server/index.js) | WebSocket ↔ Pyright stdio bridge. Adds/strips `Content-Length` framing. |
| [docs/lsp-server/package.json](lsp-server/package.json) | Standalone deps (`pyright`, `ws`). |
| [scripts/sync-fw.mjs](../scripts/sync-fw.mjs) | `npm run sync-fw`: makes the copies above, `src/device/firmwareFs.json` and the protocol numbers ([HUB_PROTOCOL.md](HUB_PROTOCOL.md)), then runs `export-desktop`. |

---

## How to change X

- **Add or fix a hub API symbol** — change the stub in the firmware repo, run `make check-stubs` in its `ports/b2op/` (it compares the stubs with the C++ bindings), then `npm run sync-fw` here.
- **Support a new LSP feature (definition, references, rename, …)** — advertise it in the client's `initialize` capabilities and register the matching Monaco provider in `lspClient.ts` (Pyright already implements the server side).
- **Change transport framing** — both `transport.ts` and `docs/lsp-server/index.js` must stay in sync. Currently: raw JSON per message.
- **Change LSP mode default** — `DEFAULT_EDITOR_SETTINGS.lspMode` in `src/settings/editorSettings.ts`.
- **Point at a different Pyright version** — bump `docs/lsp-server/package.json` (the client-side worker does not use Pyright itself).
- **Refresh all stubs from firmware** — `npm run sync-fw`, or `npm run sync-fw -- --src <firmware repo>` when it is not at `../b2op-hub-micropython`. It stops when the firmware's `make check-stubs` fails or one of the source folders is missing, and warns about uncommitted changes there. `-- --check` only compares; `tests/apiCopies.spec.ts` does the same when the firmware repo is there.
- **Add a name that the firmware repo's stubs cannot have** — put a `.pyi` fragment at the same relative path below `scripts/stubs-overlay/` (there is none now). `sync-fw` appends it to the copy.
- **A module, colour or method was added** — `tests/apiCopies.spec.ts` names what is missing: a title in `src/docs/apiModel.ts`, a colour in `COLOR_OPTIONS` and `LPF2_TO_RGB`, or a name in live mode's Python modules (`src/run/live/py/`).

---

## Known limits

- Single file: the client treats `project.source` as one document at `file:///workspace/main.py`. No multi-file / package support on the browser side.
- Stub parser (Docs tab) is regex-based. Handles the shape of the vendored stubs but is not a spec-compliant Python parser — anomalies in future stub imports may need parser tweaks in `stubParser.ts`.
- LVGL stub is huge (~470 KB). Only the worker loads it, as part of a JSON file fetched when the server starts.

---

## Verification checklist

1. `npm run build` — TS + Vite bundle succeed. Worker chunk emitted.
2. `npm run dev`; open Python project; verify `hub.<Ctrl-Space>` shows `ports`, `buttons`, `imu`, `lcd`, `log`, `board`, `powerOff`.
3. Hover `hub.ports.LED.setRgbColor` → signature + type from stub.
4. Type `foo(` after `hub.powerOff` → signature help panel opens.
5. Type `def f(:` — bracket diagnostic surfaces as red squiggle.
6. Toggle Settings → Off → completions vanish.
7. Toggle Settings → Remote, run `docs/lsp-server`, retry (2)–(5); expect richer diagnostics (real type errors).
8. `npm test` — stub loader and settings default tests pass.
