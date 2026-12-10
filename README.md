# B2OP-Hub-blocks

Browser-based IDE for programming B2OP Hub (ESP32-S3) microcontrollers. Build programs visually with drag-and-drop blocks or write MicroPython directly in the built-in editor — then upload and run them on the hub over Bluetooth or USB, with live console output streamed back to the browser.

## What it is

B2OP-Hub-blocks generates MicroPython from a Blockly block workspace, uploads the source to the hub via a custom binary protocol over BLE NUS or USB CDC, and streams program output back in real time. A Monaco-based Python editor with optional Pyright LSP completions is available as an alternative to the block view.

No native install needed. Runs entirely in the browser (Chrome / Edge with Web Bluetooth or Web Serial support).

## Tech stack

- **UI** — React 19, Zustand
- **Block editor** — Blockly + scratch-blocks (Scratch-style rounded blocks)
- **Python editor** — Monaco Editor
- **LSP** — in-browser stub-driven Pyright worker (default) or remote Pyright over WebSocket
- **Device** — custom HubProtocol over BLE NUS (Web Bluetooth) and USB CDC (Web Serial)
- **Build** — Vite, TypeScript

## Getting started

```sh
npm install
npm run dev
```

Open `http://localhost:5173` in Chrome or Edge.

Projects are stored in this browser by default. On a shared computer, open a folder of your own instead (Projects tab → *Open workspace folder…*, e.g. on a USB stick; Chrome / Edge), use a guest session (nothing is stored until the tab closes), or remove everything with Settings → General → *Clear my data*. Every upload also puts the project's manifest on the hub, so a project can be opened again from the hub itself (Projects → *Open from hub…*).

To connect a hub: open the **Devices** tab in the sidebar, click **Connect**, then choose **Bluetooth** or **USB** (or *Bluetooth: hub by name…* when many hubs are around). The hub must be running the B2OP firmware with `main.py` active. Several hubs can be connected at once; click one to make it the Run target, or pick a file for each hub in the Devices tab to run different files on different hubs.

## Build

```sh
npm run build
```

Output goes to `dist/`. Serve as a static site.

## Testing

```sh
npm test
```

Runs the Vitest suite (protocol, LSP, codegen, project format, mock device).

## Desktop version

A native version for Linux and Windows is being built in C++ in [desktop/](desktop/README.md). The web app does not need its git submodules. After changing web sources that it uses, run `npm run export-desktop`.

## Documentation

| Document | What it covers |
| --- | --- |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | High-level architecture: three layers, data flow, key design decisions |
| [docs/PROGRAM_MODEL.md](docs/PROGRAM_MODEL.md) | How programs execute on the hub, block categories, Hub Python API reference |
| [docs/HUB_PROTOCOL.md](docs/HUB_PROTOCOL.md) | Full HubProtocol spec: frame format, command semantics, firmware requirements |
| [docs/PYTHON_EDITOR_LSP.md](docs/PYTHON_EDITOR_LSP.md) | LSP pipeline, file map, how to extend completions, known limits |
| [docs/ROADMAP.md](docs/ROADMAP.md) | Deferred features: LVGL blocks, advanced hub/motor, backend, scratch-blocks migration |
| [docs/lsp-server/README.md](docs/lsp-server/README.md) | Running the optional remote Pyright server for full type checking |

## License

Copyright (C) 2026 — [Rbel12b](https://github.com/Rbel12b)

Licensed under the GNU Affero General Public License, version 3 or (at your option) any later version (`AGPL-3.0-or-later`). See [LICENSE](LICENSE.txt).
