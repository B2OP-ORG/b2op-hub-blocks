#!/usr/bin/env node
// Export data that exists only as TypeScript (translations, block definitions, …) as JSON
// into desktop/data/generated/. The C++ build must not need Node.js, so the result is
// committed. Results of web app code that the C++ version of it must reproduce go to
// desktop/tests/data/golden/.
//
// Usage:
//   npm run export-desktop              write the files
//   npm run export-desktop -- --check   only compare; fails when a file is out of date (CI)
//
// `npm version` runs the export as well, because version.json changes with every bump.

import { promises as fs } from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { createServer } from "vite";
import { blockExporters, blockGoldenExporters, blocklyNodePlugin } from "./desktop-blocks.mjs";
import { codegenExporters, codegenGoldenExporters } from "./desktop-codegen.mjs";
import { sceneGoldenExporters } from "./desktop-scenes.mjs";
import { remoteGoldenExporters } from "./desktop-remote.mjs";
import { docsExporters, docsGoldenExporters } from "./desktop-docs.mjs";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const DEST = path.join(REPO_ROOT, "desktop/data/generated");
export const GOLDEN_DEST = path.join(REPO_ROOT, "desktop/tests/data/golden");

/**
 * One entry per data set. `data` gets a loader for web modules (path from the repo root) and
 * returns what goes into the file. The result must depend on the sources only: no
 * timestamps, no random order.
 *
 * An entry with `tree` instead copies the .py files below `from` into that folder.
 *
 * @type {({ file: string, data: (load: (module: string) => Promise<any>) => Promise<unknown> } | { tree: string, from: string })[]}
 */
export const exporters = [
  // Live mode's Python shims, shared with the web app (src/run/live/py): plain files.
  { tree: "live", from: "src/run/live/py" },
  {
    file: "version.json",
    data: async (load) => ({ version: (await load("/src/version/versions.ts")).APP_VERSION }),
  },
  {
    file: "theme.json",
    data: async (load) => {
      const { palette } = await load("/src/ui/theme.ts");
      return { dark: exportPalette(palette(true)), light: exportPalette(palette(false)) };
    },
  },
  {
    // Colours of the code editor: the web app's Dark+ / Light+ (src/highlight/), by token kind
    // of the desktop tokenizer and by semantic token type.
    file: "codeTheme.json",
    data: async () => {
      const [dark, light] = await Promise.all([import("@shikijs/themes/dark-plus"), import("@shikijs/themes/light-plus")]);
      return { dark: exportCodeTheme(dark.default, true), light: exportCodeTheme(light.default, false) };
    },
  },
  {
    // { code, name } of every language, in the order of the settings.
    file: "i18n/languages.json",
    data: async (load) => (await load("/src/i18n/languages.ts")).LANGUAGES.map(({ code, name }) => ({ code, name })),
  },
  ...["en", "hu"].map((code) => ({
    file: `i18n/${code}.json`,
    data: async (load) => {
      const { languageInfo, LANGUAGES } = await load("/src/i18n/languages.ts");
      const exported = exporters.filter((e) => /^i18n\/(?!languages)/.test(e.file)).length;
      if (LANGUAGES.length !== exported) throw new Error("A language is missing in scripts/export-desktop.mjs");
      const { flatten } = await load("/src/i18n/check.ts");
      return checkMessages(code, flatten(await languageInfo(code).messages()));
    },
  })),
  ...blockExporters,
  ...codegenExporters,
  ...docsExporters,
];

/** Like `exporters`, for the folder of the C++ tests. */
export const goldenExporters = [
  {
    file: "protocol.json",
    data: async (load) => goldenProtocol(await load("/src/device/protocol/index.ts"), await load("/src/device/cmdHelpers.ts"),
      await load("/src/device/protocolFeatures.ts"), await load("/src/device/sim/mockFrames.ts")),
  },
  {
    file: "projects.json",
    data: async (load) => goldenProjects(await load("/src/project/serialize.ts"), await load("/src/project/format.ts"),
      await load("/src/project/assets.ts")),
  },
  ...blockGoldenExporters,
  ...codegenGoldenExporters,
  ...sceneGoldenExporters,
  ...remoteGoldenExporters,
  ...docsGoldenExporters,
];

// ── Code editor colours ──────────────────────────────────────────────────────────────────────

/** Token kinds of desktop/src/python/Tokenizer.h → TextMate scopes, best first. */
const CODE_TOKEN_SCOPES = {
  keyword: ["storage.type.function.python", "storage.type"],
  control: ["keyword.control.flow.python", "keyword.control"],
  wordOperator: ["keyword.operator.logical.python", "keyword.operator.logical"],
  constant: ["constant.language.python", "constant.language"],
  self: ["variable.parameter.function.language.special.self.python", "variable.language.special.self.python", "variable.language"],
  builtinFunction: ["support.function.builtin.python", "support.function"],
  builtinType: ["support.type.python", "support.type"],
  functionName: ["entity.name.function.python", "entity.name.function"],
  className: ["entity.name.type.class.python", "entity.name.type"],
  decorator: ["entity.name.function.decorator.python", "entity.name.function"],
  number: ["constant.numeric.dec.python", "constant.numeric"],
  string: ["string.quoted.single.python", "string"],
  escape: ["constant.character.escape.python", "constant.character.escape"],
  formatBrace: ["constant.character.format.placeholder.other.python", "storage.type.format.python", "keyword.operator"],
  comment: ["comment.line.number-sign.python", "comment"],
  operator: ["keyword.operator.arithmetic.python", "keyword.operator"],
};

/** Same as SEMANTIC_SCOPES in src/highlight/shiki.ts: keep both alike. */
const CODE_SEMANTIC_SCOPES = {
  namespace: ["entity.name.namespace"],
  type: ["entity.name.type", "support.type"],
  class: ["entity.name.type.class", "support.class"],
  enum: ["entity.name.type.enum"],
  typeParameter: ["entity.name.type.parameter"],
  parameter: ["variable.parameter"],
  selfParameter: ["variable.parameter"],
  clsParameter: ["variable.parameter"],
  variable: ["variable.other.readwrite", "entity.name.variable"],
  "variable.readonly": ["variable.other.constant"],
  property: ["variable.other.property"],
  "property.readonly": ["variable.other.constant.property", "variable.other.constant"],
  enumMember: ["variable.other.enummember"],
  function: ["entity.name.function", "support.function"],
  method: ["entity.name.function.member", "support.function"],
  decorator: ["entity.name.decorator", "entity.name.function"],
};

/** Monaco's own colours for what Dark+ / Light+ leave out (vs-dark / vs). */
const CODE_EDITOR_DEFAULTS = {
  dark: {
    "editor.selectionBackground": "#264F78", "editorLineNumber.foreground": "#858585",
    "editorLineNumber.activeForeground": "#C6C6C6", "editorCursor.foreground": "#AEAFAD",
    "editor.lineHighlightBorder": "#282828", "editorWhitespace.foreground": "#E3E4E229",
    "editorBracketMatch.background": "#0064001A", "editorBracketMatch.border": "#888888",
    "editorBracketHighlight.foreground1": "#FFD700", "editorBracketHighlight.foreground2": "#DA70D6",
    "editorBracketHighlight.foreground3": "#179FFF", "editorBracketHighlight.unexpectedBracket.foreground": "#FF1212CC",
    "editorError.foreground": "#F14C4C", "editorWarning.foreground": "#CCA700", "editorInfo.foreground": "#3794FF",
    "editor.findMatchHighlightBackground": "#EA5C0055", "editor.wordHighlightBackground": "#575757B8",
    "editorWidget.background": "#252526", "editorWidget.border": "#454545",
  },
  light: {
    "editor.selectionBackground": "#ADD6FF", "editorLineNumber.foreground": "#237893",
    "editorLineNumber.activeForeground": "#0B216F", "editorCursor.foreground": "#000000",
    "editor.lineHighlightBorder": "#EEEEEE", "editorWhitespace.foreground": "#33333333",
    "editorBracketMatch.background": "#0064001A", "editorBracketMatch.border": "#B9B9B9",
    "editorBracketHighlight.foreground1": "#0431FA", "editorBracketHighlight.foreground2": "#319331",
    "editorBracketHighlight.foreground3": "#7B3814", "editorBracketHighlight.unexpectedBracket.foreground": "#FF1212CC",
    "editorError.foreground": "#E51400", "editorWarning.foreground": "#BF8803", "editorInfo.foreground": "#1A85FF",
    "editor.findMatchHighlightBackground": "#EA5C0055", "editor.wordHighlightBackground": "#57575740",
    "editorWidget.background": "#F3F3F3", "editorWidget.border": "#C8C8C8",
  },
};

/** "#RGB", "#RRGGBB" or "#RRGGBBAA" → "#rrggbbaa". */
function rgba(colour) {
  let c = colour.replace("#", "").toLowerCase();
  if (c.length === 3 || c.length === 4) c = [...c].map((x) => x + x).join("");
  return "#" + (c.length === 6 ? c + "ff" : c);
}

function exportCodeTheme(theme, dark) {
  // Simple scopes only (no "a b" descendant selectors), like resolveScope in src/highlight/shiki.ts.
  const rules = [];
  for (const rule of theme.tokenColors) {
    if (!rule.settings?.foreground) continue;
    const scopes = Array.isArray(rule.scope) ? rule.scope : String(rule.scope ?? "").split(",");
    for (const scope of scopes.map((x) => x.trim()).filter((x) => x && !x.includes(" "))) rules.push({ scope, foreground: rule.settings.foreground });
  }
  const resolve = (scope) => {
    let best;
    for (const r of rules) if ((scope === r.scope || scope.startsWith(r.scope + ".")) && (!best || r.scope.length >= best.scope.length)) best = r; // later rules win, as in VS Code
    return best?.foreground;
  };
  const first = (scopes) => { for (const s of scopes) { const f = resolve(s); if (f) return rgba(f); } return undefined; };
  const foreground = rgba(theme.colors["editor.foreground"] ?? (dark ? "#D4D4D4" : "#000000"));
  const tokens = { text: foreground, identifier: foreground, punctuation: foreground, bracket: foreground };
  for (const [kind, scopes] of Object.entries(CODE_TOKEN_SCOPES)) tokens[kind] = first(scopes) ?? foreground;
  const semantic = {};
  for (const [type, scopes] of Object.entries(CODE_SEMANTIC_SCOPES)) { const f = first(scopes); if (f) semantic[type] = f; }
  const editor = {};
  const colours = { ...CODE_EDITOR_DEFAULTS[dark ? "dark" : "light"], ...theme.colors };
  for (const key of ["editor.background", "editor.foreground", ...Object.keys(CODE_EDITOR_DEFAULTS.dark), "editorIndentGuide.background1", "editorIndentGuide.activeBackground1"]) {
    if (colours[key]) editor[key] = rgba(colours[key]);
  }
  return { editor, tokens, semantic };
}

/** Bytes for JSON: text when it is UTF-8, else base64. */
function encodeBytes(bytes) {
  try {
    return { text: new TextDecoder("utf-8", { fatal: true }).decode(bytes) };
  } catch {
    return { base64: Buffer.from(bytes).toString("base64") };
  }
}

/**
 * Projects as the web app writes them into a folder ("written": the files, byte for byte), and
 * folders as the web app reads them ("read": what it makes of them). The desktop app must
 * write the same bytes and read the same projects.
 */
async function goldenProjects({ projectToEntries, entriesToProject, MANIFEST_NAME }, { newMultiFileProject, withBlocksHeader }, { sha256Hex }) {
  const enc = (t) => new TextEncoder().encode(t);
  const fixed = (p, id) => ({ ...p, id, createdAt: "2026-01-01T00:00:00.000Z", updatedAt: "2026-01-01T00:00:00.000Z", version: "2.20.0" });
  const png = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3]);
  const original = new Uint8Array([0xff, 0xd8, 0xff, 9, 8, 7]);
  const pngHash = await sha256Hex(png), originalHash = await sha256Hex(original);

  const robots = fixed(newMultiFileProject("Árvíztűrő \"robots\"", "python"), "4b3f2a1e-0000-4000-8000-000000000001");
  robots.files[0].content = "from hub import port\r\nprint('Windows line ends')\r\n";
  robots.files.push({ id: "b", name: "lib/b.py", content: "B = 1\n", mode: "python" });
  robots.files.push({ id: "c", name: "ctl.remote", content: "{\n  \"files\": [\n    \"main.py\"\n  ]\n}\n" });
  robots.files.push({ id: "n", name: "notes/ő.txt", content: "" });
  robots.files.push({ id: "i", name: "pic.png", content: "", asset: { hash: pngHash, type: "image/png", size: png.length,
    source: { hash: originalHash, type: "image/jpeg", size: original.length, width: 300, height: 200, crop: { x: 1, y: 2, w: 30, h: 20 } } } });
  robots.folders = ["empty", "lib", "notes"];
  robots.hubs = [{ chipId: "3C84AABBCCDD", entry: "main.py", name: "Rex" }, { chipId: "3C84AABBCCEE", entry: "lib/b.py" }];
  robots.unassigned = [{ name: "Robot 3", entry: "lib/b.py" }];
  robots.settings = { ...robots.settings, board: "Generic ESP32-S3", fileBoards: { "lib/b.py": "B2OP Hub" } };

  const blocks = fixed(newMultiFileProject("Blocks", "blocks"), "4b3f2a1e-0000-4000-8000-000000000002");
  blocks.files[0].content = withBlocksHeader({ blocks: { languageVersion: 0, blocks: [] } }, "print(1)\n");

  const written = [];
  for (const [name, p] of [["robots", robots], ["blocks", blocks]]) {
    const assets = new Map([[pngHash, png], [originalHash, original]]);
    const { files, emptyDirs } = projectToEntries(p, assets);
    const out = {};
    for (const [path, bytes] of [...files].sort(([a], [b]) => (a < b ? -1 : 1))) out[path] = encodeBytes(bytes);
    written.push({ name, files: out, emptyDirs });
  }

  const reads = [
    {
      name: "version 2 with roles",
      files: {
        "main.py": "x",
        "b.py": "",
        "ctl.remote": JSON.stringify({ format: "b2op-remote", version: 1, widgets: [], roles: ["r1", "gone"] }),
        [MANIFEST_NAME]: JSON.stringify({ format: "b2op-project", version: 2, id: "old", title: "Old", settings: {}, modes: { "main.py": "blocks" }, folders: [],
          targets: [{ id: "r1", role: "Robot 1", entry: "main.py", board: "Generic ESP32-S3" }, { id: "r2", role: "Robot 2", entry: "b.py" }] }),
      },
      dirs: [],
    },
    {
      name: "version 1 zip manifest",
      files: { "main.py": "x", [MANIFEST_NAME]: JSON.stringify({ format: "b2op-project-zip", version: 1, title: "Zip", settings: { liveMode: true }, modes: { "main.py": "python" }, folders: ["a"] }) },
      dirs: ["lib"],
    },
    {
      name: "no manifest",
      files: { "main.py": "print(1)", "lib/x.py": "", "data.bin": null, "pic.gif": "GIF89a" },
      dirs: ["empty"],
    },
  ];
  const read = [];
  for (const r of reads) {
    const files = new Map(Object.entries(r.files).map(([k, v]) => [k, v === null ? new Uint8Array([0xff, 0xfe, 0, 0x80]) : enc(v)]));
    const { project, skipped } = await entriesToProject(files, "fallback", sha256Hex, { dirs: r.dirs });
    const input = {};
    for (const [k, v] of files) input[k] = encodeBytes(v);
    read.push({
      name: r.name,
      input,
      dirs: r.dirs,
      result: {
        title: project.title,
        ...(r.files[MANIFEST_NAME] && JSON.parse(r.files[MANIFEST_NAME]).id ? { id: project.id } : {}),
        version: project.version ?? "",
        settings: project.settings,
        folders: project.folders,
        hubs: project.hubs,
        unassigned: project.unassigned ?? [],
        files: project.files.map((f) => ({ name: f.name, ...(f.mode ? { mode: f.mode } : {}), ...(f.asset ? { hash: f.asset.hash } : { content: f.content }) })),
        skipped,
      },
    });
  }
  return { written, read };
}

/** Messages of the hub protocol as the web app encodes them, in hexadecimal. */
function goldenProtocol(protocol, { Cmd, CmdId }, { PROTO_FEATURES }, { helloBoardPayload }) {
  const {
    KIND, REMOTE_OP, RemoteType, encodeVarint, makeFrame, encodeTwoPaths, encodeRemoteDef, encodeRemoteSet, packRemote,
    encodeLiveState, formatEchoFrame, formatNetValue, decodeNet, FLAGS_ECHO_RX,
  } = protocol;
  const hex = (bytes) => Buffer.from(bytes).toString("hex");
  const bytes = (n, f = (i) => i & 0xff) => Uint8Array.from({ length: n }, (_, i) => f(i));
  const utf8 = (text) => new TextEncoder().encode(text);
  const net = (...parts) => Uint8Array.from(parts.flatMap((p) => (typeof p === "string" ? [utf8(p).length, ...utf8(p)] : [p].flat())));
  const netFrames = [
    net(0, "", "go", 4), net(1, "Rex", "speed", 0, [0xff, 0xff, 0xff, 0xd8]), net(0, "Bolt", "gain", 1, [0, 0, 0xc0, 0x3f]),
    net(1, "Rex", "on", 2, 1), net(1, "Árvíz", "text", 3, "tűrő \"x\""),
  ];
  const definitions = [
    { id: 0, type: RemoteType.Int, name: "speed" }, { id: 1, type: RemoteType.Float, name: "gain" },
    { id: 2, type: RemoteType.Bool, name: "light" }, { id: 255, type: RemoteType.Str, name: "üzenet" },
  ];
  const values = [
    { id: 0, type: RemoteType.Int, value: -40 }, { id: 1, type: RemoteType.Float, value: 0.5 },
    { id: 2, type: RemoteType.Bool, value: true }, { id: 255, type: RemoteType.Str, value: "é".repeat(200) },
  ];
  const echo = (direction, kind, seq, payload) => ({
    direction, kind, seq, payload: hex(payload), toHubFlag: FLAGS_ECHO_RX, text: formatEchoFrame({ direction, kind, seq, flags: 0, payload }),
  });
  return {
    kinds: KIND,
    commands: CmdId,
    features: PROTO_FEATURES,
    varints: [0, 1, 127, 128, 300, 16383, 16384, 2097151, 2097152, 268435455].map((n) => [n, hex(encodeVarint(n))]),
    frames: [0, 1, 127, 128, 1028].map((n) => ({ kind: KIND.DATA, seq: n & 0xff, flags: 1, size: n, frame: hex(makeFrame(KIND.DATA, n & 0xff, 1, bytes(n))) })),
    twoPaths: { from: "/sd/a.py", to: "/sd/mappa/új.py", payload: hex(encodeTwoPaths("/sd/a.py", "/sd/mappa/új.py")) },
    hello: {
      hub: hex(helloBoardPayload({ deviceName: "Rex", chipId: "a1b2c3d4e5f6" })),
      generic: hex(helloBoardPayload({ deviceName: "Bolt", chipId: "0011223344AA", board: "generic", protoVer: 0x01040002 })),
      old: hex(helloBoardPayload({ deviceName: "Rex", chipId: "0011223344AA", protoVer: 0x01020000 })),
    },
    remote: {
      define: packRemote(REMOTE_OP.DEFINE, definitions.map(encodeRemoteDef)).map(hex),
      set: packRemote(REMOTE_OP.SET, values.map(encodeRemoteSet)).map(hex),
      packed: packRemote(REMOTE_OP.DEFINE, Array.from({ length: 40 }, (_, id) => encodeRemoteDef({ id, type: 0, name: "n".repeat(20) })), 100).map(hex),
    },
    live: hex(encodeLiveState({
      buttons: { mask: 0b10, edges: 0b11 }, orientation: { pitch: 1.5, yaw: -170.25, roll: 0.125 }, battery: { mv: 7821, pct: 64, state: 2 },
      portTypes: new Map([[0, 48], [5, 0]]), portValues: [{ port: 0, mode: 2, values: [90] }, { port: 1, mode: 5, values: [1, -2.5, 1024] }],
      motion: { accel: [1, 2, 1000.5], gyro: [-3, 4, 5], calibrated: true },
    })),
    net: netFrames.map((f) => ({ payload: hex(f), value: formatNetValue(decodeNet(f).value) })),
    echo: [
      echo("rx", KIND.READ, 7, utf8("/sd/x.py")), echo("tx", KIND.OK, 0, new Uint8Array()), echo("tx", KIND.DATA, 255, bytes(20)),
      echo("tx", KIND.STDOUT, 255, utf8('é "x"\n')), echo("rx", 0x77, 1, bytes(3)),
    ],
    commandPayloads: {
      HUB_GET_BATTERY: hex(Cmd.hubGetBattery()), HUB_GET_BUTTONS: hex(Cmd.hubGetButtons()), HUB_GET_ORIENTATION: hex(Cmd.hubGetOrientation()),
      PORT_GET_VALUE: hex(Cmd.portGetValue(3, 2)), PORT_GET_DEVICE_TYPE: hex(Cmd.portGetDeviceType(5)),
    },
  };
}

/** "#rgb…" and "rgba(…)" colours as "#rrggbbaa"; the shadow becomes its colour alone. */
export function exportPalette(palette) {
  const hex = (n) => Math.round(Number(n)).toString(16).padStart(2, "0");
  const colour = (name, css) => {
    if (/^#[0-9a-f]{6}$/i.test(css)) return css.toLowerCase() + "ff";
    const m = /rgba\((\d+),\s*(\d+),\s*(\d+),\s*([\d.]+)\)$/.exec(css);
    if (!m) throw new Error(`theme.ts: cannot export ${name}: ${css}`);
    return `#${hex(m[1])}${hex(m[2])}${hex(m[3])}${hex(Number(m[4]) * 255)}`;
  };
  return Object.fromEntries(Object.entries(palette).filter(([k]) => k !== "dark").map(([k, v]) => [k, colour(k, v)]));
}

/** Tags that the desktop app's rich text label draws. */
const TEXT_TAGS = ["b", "strong", "i", "em", "code", "kbd", "br"];

/**
 * Fails on i18next features that the desktop app's small tr() does not have. It knows
 * {{name}} values and the plural forms "one" and "other", which is all that English and
 * Hungarian need.
 */
export function checkMessages(language, messages) {
  for (const [key, text] of Object.entries(messages)) {
    const fail = (problem) => { throw new Error(`${language}: ${key}: ${problem} is not supported by the desktop app`); };
    const plural = /_(zero|two|few|many)$/.exec(key);
    if (plural) fail(`plural form "${plural[1]}"`);
    if (key.endsWith("_one") && !(key.replace(/_one$/, "_other") in messages)) fail('"one" without "other"');
    if (text.includes("$t(")) fail("nesting");
    for (const [placeholder] of text.matchAll(/\{\{.*?\}\}/g)) {
      if (!/^\{\{\w+\}\}$/.test(placeholder)) fail(placeholder);
    }
    // "<name>" alone is ordinary text; a closing tag makes it markup.
    for (const [tag, name] of text.matchAll(/<\/([\w-]+)>/g)) {
      if (!TEXT_TAGS.includes(name)) fail(tag);
    }
  }
  return messages;
}

/** File contents by name, in the order of `list`. */
export async function buildFiles(list = exporters, root = REPO_ROOT) {
  const server = await createServer({
    root,
    configFile: path.join(root, "vite.config.ts"),
    logLevel: "error",
    appType: "custom",
    server: { middlewareMode: true, hmr: false, ws: false, watch: null },
    optimizeDeps: { noDiscovery: true, include: [] },
    plugins: [blocklyNodePlugin()],
    ssr: { noExternal: ["blockly"] },
  });
  try {
    const files = new Map();
    // One function for all: exporters keep what they collected by it.
    const load = (module) => server.ssrLoadModule(module);
    for (const { file, data, tree, from } of list) {
      // A folder copied as it is (the live-mode shims).
      if (tree) {
        for (const name of await listFiles(path.join(root, from))) {
          if (name.endsWith(".py")) files.set(`${tree}/${name}`, await fs.readFile(path.join(root, from, name), "utf8"));
        }
        continue;
      }
      files.set(file, JSON.stringify(await data(load), null, 2) + "\n");
    }
    return files;
  } finally {
    await server.close();
  }
}

/** Every file below `dir`, "/"-joined and sorted. A missing folder is empty. */
async function listFiles(dir) {
  const entries = await fs.readdir(dir, { recursive: true, withFileTypes: true }).catch((e) => {
    if (e.code === "ENOENT") return [];
    throw e;
  });
  return entries
    .filter((e) => e.isFile())
    .map((e) => path.relative(dir, path.join(e.parentPath, e.name)).split(path.sep).join("/"))
    .sort();
}

/** What differs between `files` and the folder, one line each. */
export async function findDifferences(files, dir = DEST) {
  const existing = new Set(await listFiles(dir));
  const differences = [];
  for (const [name, content] of files) {
    if (!existing.delete(name)) differences.push(`missing: ${name}`);
    else if ((await fs.readFile(path.join(dir, name), "utf8")) !== content) differences.push(`out of date: ${name}`);
  }
  for (const name of existing) differences.push(`not exported any more: ${name}`);
  return differences;
}

/** Makes the folder contain exactly `files`. */
export async function writeFiles(files, dir = DEST) {
  for (const name of await listFiles(dir)) {
    if (!files.has(name)) await fs.rm(path.join(dir, name));
  }
  for (const [name, content] of files) {
    const target = path.join(dir, name);
    await fs.mkdir(path.dirname(target), { recursive: true });
    await fs.writeFile(target, content);
  }
}

async function main(argv) {
  const unknown = argv.filter((a) => a !== "--check");
  if (unknown.length) {
    console.error(`Unknown argument: ${unknown[0]}\nUsage: npm run export-desktop [-- --check]`);
    return 2;
  }
  const check = argv.includes("--check");
  let outOfDate = false;
  for (const [list, dir] of [[exporters, DEST], [goldenExporters, GOLDEN_DEST]]) {
    const files = await buildFiles(list);
    const differences = await findDifferences(files, dir);
    const name = path.relative(REPO_ROOT, dir);
    if (!differences.length) {
      console.log(`${name} is up to date (${files.size} files)`);
    } else if (check) {
      console.error(`${name} is not up to date:\n  ${differences.join("\n  ")}`);
      outOfDate = true;
    } else {
      await writeFiles(files, dir);
      console.log(`${name} updated:\n  ${differences.join("\n  ")}`);
    }
  }
  if (outOfDate) {
    console.error("Run: npm run export-desktop");
    return 1;
  }
  return 0;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  process.exitCode = await main(process.argv.slice(2));
}
