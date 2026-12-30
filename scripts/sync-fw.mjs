#!/usr/bin/env node
// Copy what the editor needs from the firmware repo. The result is committed; never edit it here.
//
//   src/lsp/stubs/files/       the .pyi stubs, MicroPython's typings, and the .py files the
//                              firmware puts on the hub
//   src/lsp/stubs/source.json  the commits they came from
//   src/device/firmwareFs.json the files the firmware build puts on the flash file system. On
//                              boards without an SD card the editor keeps one project in / next
//                              to them: replacing that project must never delete them.
//   src/device/protocol/protocolIds.json   the numbers of the hub protocol, and made from it
//   src/device/protocol/ids.ts             the constants of the web app and
//   desktop/src/device/include/device/ProtocolIds.h   those of the desktop app
//
// Usage:
//   npm run sync-fw                      firmware repo at ../b2op-hub-micropython
//   npm run sync-fw -- --src <path>      somewhere else
//   npm run sync-fw -- --check           only compare; fails when a copy is out of date
//
// Without --check it first runs the firmware's own `make check-stubs`, and at the end
// `export-desktop`, because the desktop app's data is made from the stubs too.
//
// Text in scripts/stubs-overlay/<path>.pyi, if there is any, is appended to the copy of
// that file: for names that exist on the hub but not in the firmware repo's stubs.

import { spawnSync } from "node:child_process";
import { promises as fs } from "node:fs";
import path from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { protocolIdsCpp, protocolIdsTs } from "./protocol-ids.mjs";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const STUBS = "src/lsp/stubs/files";
const SOURCE = "src/lsp/stubs/source.json";
const FIRMWARE_FS = "src/device/firmwareFs.json";
const FS_DIR = "ports/b2op/fs";
const PROTOCOL_IDS = "docs/source/hub/protocol_ids.json";
export const DEFAULT_SRC = path.resolve(REPO_ROOT, "../b2op-hub-micropython");

/** Folders in the firmware repo and where they go below STUBS. Of two files for one place the later wins. */
const FOLDERS = [
  { from: FS_DIR, to: "" },
  { from: "stubs", to: "" },
  { from: "modules/Lpf2/stubs/lpf2", to: "lpf2" },
  { from: "typings", to: "typings" },
];

const HINTS = {
  "modules/Lpf2/stubs/lpf2": "check out the submodule: git submodule update --init modules/Lpf2",
  typings: "git ignores that folder; in the firmware repo: pip install --target typings micropython-esp32-stubs",
};

/** Every file under `dir`, as "/"-joined paths relative to it; none when it does not exist. */
async function walk(dir, rel = "") {
  let entries;
  try {
    entries = await fs.readdir(path.join(dir, rel), { withFileTypes: true });
  } catch (e) {
    if (e.code === "ENOENT" && !rel) return [];
    throw e;
  }
  const out = [];
  for (const e of entries) {
    const r = rel ? `${rel}/${e.name}` : e.name;
    if (e.isDirectory()) {
      if (e.name !== "__pycache__") out.push(...(await walk(dir, r)));
    } else if (e.isFile()) out.push(r);
  }
  return out.sort();
}

/**
 * Device paths a source file in fs/ ends up at. Mirrors the staging rule in
 * ports/b2op/esp32_common.cmake: every .py is compiled to .mpy except main.py / boot.py in the
 * root; other files are copied as they are. Both the .mpy and the .py name are listed, so files
 * from older builds (which shipped .py) stay protected too.
 */
function devicePaths(rel) {
  const compiled = rel.endsWith(".py") && rel !== "main.py" && rel !== "boot.py";
  return compiled ? [`/${rel.slice(0, -3)}.mpy`, `/${rel}`] : [`/${rel}`];
}

/** All copies as they should be: path from the repo root → content. Writes nothing. */
export async function buildCopies(src, { overlay = path.join(REPO_ROOT, "scripts/stubs-overlay") } = {}) {
  const lists = await Promise.all(FOLDERS.map((f) => walk(path.join(src, f.from))));
  // A folder that is not there must not look like one whose files are gone.
  const missing = FOLDERS.map((f) => f.from).filter((_, i) => !lists[i].length);
  if (missing.length) {
    throw new Error(`Not in ${src}, or empty:\n` + missing.map((m) => `  ${m}${HINTS[m] ? ` (${HINTS[m]})` : ""}`).join("\n"));
  }
  const protocolJson = await fs.readFile(path.join(src, PROTOCOL_IDS)).catch(() => {
    throw new Error(`Not in ${src}: ${PROTOCOL_IDS} (make -C ports/b2op stubs writes it)`);
  });
  const files = new Map();
  for (const [i, { from, to }] of FOLDERS.entries()) {
    for (const rel of lists[i]) files.set(path.posix.join(STUBS, to, rel), await fs.readFile(path.join(src, from, rel)));
  }
  for (const rel of await walk(overlay)) {
    const file = path.posix.join(STUBS, rel);
    const extra = await fs.readFile(path.join(overlay, rel), "utf8");
    const base = files.get(file)?.toString("utf8").trimEnd();
    files.set(file, Buffer.from(base ? `${base}\n\n\n# --- scripts/stubs-overlay ---\n${extra}` : extra));
  }
  const onHub = [...new Set(lists[0].flatMap(devicePaths))].sort();
  files.set(FIRMWARE_FS, Buffer.from(JSON.stringify(
    { "//": `Generated by scripts/sync-fw.mjs from the firmware's ${FS_DIR}. Do not edit.`, files: onHub }, null, 2) + "\n"));
  const ids = JSON.parse(protocolJson.toString("utf8"));
  files.set("src/device/protocol/protocolIds.json", protocolJson);
  files.set("src/device/protocol/ids.ts", Buffer.from(protocolIdsTs(ids)));
  files.set("desktop/src/device/include/device/ProtocolIds.h", Buffer.from(protocolIdsCpp(ids)));
  return files;
}

/** What is different below `root`, one line each. */
export async function findDifferences(files, root = REPO_ROOT) {
  const out = [];
  for (const [file, content] of files) {
    const now = await fs.readFile(path.join(root, file)).catch(() => null);
    if (!now) out.push(`missing: ${file}`);
    else if (!now.equals(content)) out.push(`out of date: ${file}`);
  }
  for (const rel of await walk(path.join(root, STUBS))) {
    if (!files.has(`${STUBS}/${rel}`)) out.push(`not in the firmware repo: ${STUBS}/${rel}`);
  }
  return out;
}

/** Writes what changed and deletes what is gone. */
export async function writeCopies(files, root = REPO_ROOT) {
  for (const [file, content] of files) {
    const dest = path.join(root, file);
    const now = await fs.readFile(dest).catch(() => null);
    if (now?.equals(content)) continue;
    await fs.mkdir(path.dirname(dest), { recursive: true });
    await fs.writeFile(dest, content);
  }
  const stubs = path.join(root, STUBS);
  for (const rel of await walk(stubs)) {
    if (files.has(`${STUBS}/${rel}`)) continue;
    await fs.rm(path.join(stubs, rel));
    // Folders that are empty now.
    for (let dir = path.dirname(rel); dir !== "."; dir = path.dirname(dir)) {
      if (!(await fs.rmdir(path.join(stubs, dir)).then(() => true, () => false))) break;
    }
  }
}

function git(repo, ...args) {
  const r = spawnSync("git", ["-C", repo, ...args], { encoding: "utf8" });
  if (r.status !== 0) throw new Error(`git ${args.join(" ")} in ${repo}: ${r.stderr?.trim() || r.error?.message}`);
  return r.stdout.trim();
}

/** The commits the copies came from. `dirty`: there were changes that are in no commit. */
async function sourceInfo(src) {
  const state = (repo) => ({
    commit: git(repo, "rev-parse", "HEAD"),
    dirty: git(repo, "status", "--porcelain", "--ignore-submodules=dirty") !== "",
  });
  const repos = { firmware: state(src) };
  for (const sub of ["lib/Lpf2", "modules/Lpf2"]) {
    // In a submodule that is not checked out git would answer for the firmware repo.
    const there = await fs.access(path.join(src, sub, ".git")).then(() => true, () => false);
    if (there) repos[sub] = state(path.join(src, sub));
  }
  // The typings are in no commit: they are PyPI packages.
  const typings = (await fs.readdir(path.join(src, "typings"))).filter((n) => n.endsWith(".dist-info"))
    .map((n) => n.slice(0, -".dist-info".length)).sort();
  return { "//": "Generated by scripts/sync-fw.mjs. Do not edit.", ...repos, typings };
}

function run(command, args, options) {
  const r = spawnSync(command, args, { stdio: "inherit", ...options });
  if (r.error) throw new Error(`${command}: ${r.error.message}`);
  if (r.status !== 0) throw new Error(`${command} ${args.join(" ")} failed`);
}

async function main() {
  let src = DEFAULT_SRC, check = false;
  const argv = process.argv.slice(2);
  while (argv.length) {
    const a = argv.shift();
    if (a === "--check") check = true;
    else if ((a === "--src" || a === "-s") && argv.length) src = path.resolve(argv.shift());
    else {
      console.log("Usage: npm run sync-fw -- [--src <firmware repo>] [--check]");
      process.exit(a === "--help" || a === "-h" ? 0 : 1);
    }
  }
  const files = await buildCopies(src);
  const differences = await findDifferences(files);
  if (check) {
    if (differences.length) throw new Error(`${differences.join("\n")}\nRun: npm run sync-fw`);
    console.log(`${files.size} copies are up to date`);
    return;
  }
  run("make", ["-C", path.join(src, "ports/b2op"), "--no-print-directory", "check-stubs"]);
  const info = await sourceInfo(src);
  for (const [name, { dirty }] of Object.entries(info).filter(([, v]) => v.dirty)) {
    if (dirty) console.warn(`warning: ${name} has uncommitted changes`);
  }
  await writeCopies(files);
  await fs.writeFile(path.join(REPO_ROOT, SOURCE), JSON.stringify(info, null, 2) + "\n");
  console.log(differences.join("\n") || "nothing changed");
  console.log(`${files.size} files from ${src}`);
  run(process.execPath, [path.join(REPO_ROOT, "scripts/export-desktop.mjs")], { cwd: REPO_ROOT });
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  main().catch((e) => { console.error(e.message); process.exit(1); });
}
