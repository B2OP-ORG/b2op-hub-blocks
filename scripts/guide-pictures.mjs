#!/usr/bin/env node
// Draw the pictures of the guides (src/docs/pictures/) from src/docs/pictures/sources/.
//
// Usage:
//   npm run guide-pictures              all of them
//   npm run guide-pictures -- desktop   blocks, hub screens and the desktop app
//   npm run guide-pictures -- web       the web app (needs Chrome or Chromium; $CHROME names another one)
//
// The desktop part is a program of the C++ build (desktop/tests/guide-pictures/), which has to
// be built first (preset linux-debug; $B2OP_GUIDE_PICTURES names another one). Its test
// `guide_pictures` fails when a picture is out of date. Nothing checks those of the web app:
// run this after changing how the web app looks.

import { spawn, spawnSync } from "node:child_process";
import { existsSync, promises as fs } from "node:fs";
import os from "node:os";
import path from "node:path";
import { fileURLToPath } from "node:url";
import { createServer } from "vite";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const PICTURES = path.join(REPO_ROOT, "src/docs/pictures");
const SIZE = { width: 1040, height: 660 };
const DENSITY = 1.5;

// ── Desktop ──────────────────────────────────────────────────────────────────────────────────

function drawDesktop() {
  const tool = process.env.B2OP_GUIDE_PICTURES ?? path.join(REPO_ROOT, "desktop/build/linux-debug/bin/b2op_guide_pictures");
  if (!existsSync(tool)) throw new Error(`Not built: ${tool}\nIn desktop/: cmake --build --preset linux-debug --target b2op_guide_pictures`);
  const { status, error } = spawnSync(tool, { stdio: "inherit" });
  if (error || status !== 0) throw new Error(`b2op_guide_pictures failed${error ? `: ${error.message}` : ""}`);
}

// ── Chrome over the DevTools protocol ────────────────────────────────────────────────────────

function findChrome() {
  const names = process.env.CHROME ? [process.env.CHROME] : ["google-chrome-stable", "google-chrome", "chromium", "chromium-browser"];
  const folders = (process.env.PATH ?? "").split(path.delimiter);
  for (const name of names) {
    for (const file of path.isAbsolute(name) ? [name] : folders.map((f) => path.join(f, name))) if (existsSync(file)) return file;
  }
  throw new Error("Chrome or Chromium is needed for the pictures of the web app ($CHROME: its path).");
}

/** Starts Chrome with an empty profile and one page; `send` calls a DevTools method of the page. */
async function startChrome(profile) {
  const chrome = spawn(findChrome(), [
    "--headless=new", "--remote-debugging-port=0", `--user-data-dir=${profile}`, "--no-first-run", "--hide-scrollbars",
    "--force-color-profile=srgb", "about:blank",
  ], { stdio: ["ignore", "ignore", "pipe"] });
  const address = await new Promise((resolve, reject) => {
    let text = "";
    chrome.stderr.on("data", (data) => {
      text += data;
      const found = /DevTools listening on (ws:\S+)/.exec(text);
      if (found) resolve(found[1]);
    });
    chrome.once("error", reject);
    chrome.once("exit", () => reject(new Error(`Chrome ended:\n${text}`)));
  });
  const pages = await (await fetch(`http://${new URL(address).host}/json/list`)).json();
  const socket = new WebSocket(pages.find((p) => p.type === "page").webSocketDebuggerUrl);
  await new Promise((resolve, reject) => {
    socket.onopen = resolve;
    socket.onerror = () => reject(new Error("No connection to Chrome"));
  });
  const waiting = new Map();
  let id = 0;
  socket.onmessage = ({ data }) => {
    const message = JSON.parse(data);
    const call = waiting.get(message.id);
    if (!call) return;
    waiting.delete(message.id);
    if (message.error) call.reject(new Error(message.error.message));
    else call.resolve(message.result);
  };
  return {
    send: (method, params = {}) => new Promise((resolve, reject) => {
      waiting.set(++id, { resolve, reject });
      socket.send(JSON.stringify({ id, method, params }));
    }),
    close: async () => {
      socket.close();
      const ended = new Promise((resolve) => chrome.once("exit", resolve));
      chrome.kill();
      await ended;
    },
  };
}

// ── Web app ──────────────────────────────────────────────────────────────────────────────────

const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));

/** Picture → the file that is open in it, what shows that it is ready, and the height of the console. */
const SHOTS = [
  { name: "run", file: "main.py", ready: ".monaco-editor .view-line span[class*=mtk]", console: 160 },
  { name: "scene-editor", file: "menu.py", ready: ".remote-canvas", console: 0 },
  { name: "remote-controller", file: "controller.remote", ready: ".remote-canvas", console: 0 },
];

/** Runs in the page: a project from the sources, open on one file. */
async function prepareInPage({ files, open, language, dark, consoleHeight }) {
  localStorage.clear();
  await import("/@vite/client"); // what vite.config.ts defines
  const { newMultiFileProject } = await import("/src/project/format.ts");
  const { saveProject, saveProjectIndex, metaOf } = await import("/src/project/storage.ts");
  const { DEFAULT_EDITOR_SETTINGS } = await import("/src/settings/editorSettings.ts");
  const { saveEditorSettings, saveSidebarLayout, DEFAULT_SIDEBAR_WIDTH } = await import("/src/settings/storage.ts");
  const project = newMultiFileProject("Robot", "python");
  project.files = files.map((f, i) => ({ id: `f${i}`, ...f }));
  project.openFileIds = project.files.slice(0, 1 + project.files.findIndex((f) => f.name === open)).map((f) => f.id);
  project.activeFileId = project.openFileIds.at(-1);
  saveProject(project);
  saveProjectIndex([metaOf(project)], project.id);
  saveEditorSettings({ ...DEFAULT_EDITOR_SETTINGS, language, darkMode: dark });
  localStorage.setItem("drawer.console", String(consoleHeight));
  // Collapsed: room for the editors, and no version number that gets old.
  saveSidebarLayout({ activeTab: "explorer", collapsed: true, width: DEFAULT_SIDEBAR_WIDTH });
}

async function drawWeb() {
  const source = (name) => fs.readFile(path.join(PICTURES, "sources", name), "utf8");
  const server = await createServer({ root: REPO_ROOT, logLevel: "error", server: { host: "127.0.0.1", port: 0, hmr: false } });
  const profile = await fs.mkdtemp(path.join(os.tmpdir(), "guide-pictures-"));
  let chrome;
  try {
    await server.listen();
    const { port } = server.httpServer.address();
    const base = `http://127.0.0.1:${port}/`;
    const { parseScene, withSceneHeader } = await server.ssrLoadModule("/src/scene/model.ts");
    const files = [
      { name: "main.py", content: await source("app/main.py"), mode: "python" },
      { name: "menu.py", content: withSceneHeader(parseScene(await source("screens/menu.json")), "") },
      { name: "controller.remote", content: await source("app/controller.remote") },
    ];
    chrome = await startChrome(profile);
    const { send } = chrome;
    const run = async (expression) => {
      const { result, exceptionDetails } = await send("Runtime.evaluate", { expression, awaitPromise: true, returnByValue: true });
      if (exceptionDetails) throw new Error(exceptionDetails.exception?.description ?? exceptionDetails.text);
      return result.value;
    };
    const waitFor = async (expression, what) => {
      for (let i = 0; i < 600; ++i) {
        // Between two pages there is nothing to ask.
        if (await run(expression).catch(() => false)) return;
        await sleep(100);
      }
      throw new Error(`Not seen in a minute: ${what}`);
    };
    const go = async (url) => {
      await send("Page.navigate", { url });
      await waitFor(`location.href === ${JSON.stringify(url)} && document.readyState === "complete"`, url);
    };
    await send("Page.enable");
    await send("Emulation.setDeviceMetricsOverride", { ...SIZE, deviceScaleFactor: DENSITY, mobile: false });
    await send("Emulation.setEmulatedMedia", { features: [{ name: "prefers-reduced-motion", value: "reduce" }] });
    for (const language of ["en", "hu"]) {
      for (const dark of [false, true]) {
        for (const shot of SHOTS) {
          // A page of the same origin that is not the app: that would save its own project over this one.
          await go(`${base}favicon.svg`);
          await run(`(${prepareInPage})(${JSON.stringify({ files, open: shot.file, language, dark, consoleHeight: shot.console })})`);
          await go(base);
          await waitFor(`!!document.querySelector(${JSON.stringify(shot.ready)})`, shot.name);
          await run("document.fonts.ready.then(() => true)");
          await sleep(1500);
          const { data } = await send("Page.captureScreenshot", { format: "png" });
          const name = `app/${shot.name}.web.${language}.${dark ? "dark" : "light"}.png`;
          await fs.writeFile(path.join(PICTURES, name), Buffer.from(data, "base64"));
          console.log(`written: ${name}`);
        }
      }
    }
  } finally {
    await chrome?.close();
    await server.close();
    await fs.rm(profile, { recursive: true, force: true, maxRetries: 5, retryDelay: 200 });
  }
}

const parts = process.argv.slice(2);
if (parts.some((p) => p !== "desktop" && p !== "web")) {
  console.error("Usage: npm run guide-pictures [-- desktop | web]");
  process.exit(2);
}
if (!parts.length || parts.includes("desktop")) drawDesktop();
if (!parts.length || parts.includes("web")) await drawWeb();
