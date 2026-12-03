#!/usr/bin/env node
// Host a firmware build for the in-editor updater (esp-web-tools): copies a
// board's build output from the firmware repo into
// public/firmware/<board>/<revision>/, writes its manifest.json and points
// src/device/boardVersions.json at it.
//
// Usage:
//   npm run host-firmware -- --board generic_esp32s3 [--src ../b2op-hub-micropython]
//
// <board> is a folder of ports/b2op/boards/; it must be built
// (ports/b2op/build-<board>). The manifest flashes the parts separately:
// bootloader, partition table, app, and the used blocks of the file system
// image (vfs.bin: littlefs puts files at a seeded spot, the rest is erased
// 0xFF) as one part per run of used blocks. littlefs ignores blocks it doesn't
// reference, so what the rest of the partition holds doesn't matter, and a
// 32 MB board's image shrinks to a few dozen KB.
//
// boardVersions.json keys are the HELLO board name / revision (BOARD_NAME /
// BOARD_VERSION in the board's Board.h). Hand-written fields of an existing
// entry (description, prepare, bootHint) are kept.

import { promises as fs } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const REPO_ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");
const VERSIONS = path.join(REPO_ROOT, "src/device/boardVersions.json");
const BLOCK = 4096;

function parseArgs(argv) {
  const out = { src: path.resolve(REPO_ROOT, "../b2op-hub-micropython"), board: null };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === "--src" || a === "-s") out.src = path.resolve(argv[++i]);
    else if (a === "--board" || a === "-b") out.board = argv[++i];
    else if (a === "--help" || a === "-h") out.help = true;
  }
  return out;
}

function fail(msg) {
  console.error(msg);
  process.exit(1);
}

/** `#define NAME "value"` from a C header. */
function cDefine(text, name) {
  return text.match(new RegExp(`#define\\s+${name}\\s+"([^"]*)"`))?.[1] ?? null;
}

/** CONFIG_<name> from an sdkconfig. */
function sdkValue(text, name) {
  const v = text.match(new RegExp(`^CONFIG_${name}=(.*)$`, "m"))?.[1];
  return v === undefined ? null : v.replace(/^"|"$/g, "");
}

/** name → offset of a partitions.csv. */
function partitions(csv) {
  const out = {};
  for (const line of csv.split("\n")) {
    const t = line.replace(/#.*/, "").trim();
    if (!t) continue;
    const [name, , , offset] = t.split(",").map((s) => s.trim());
    if (name && offset) out[name] = Number(offset);
  }
  return out;
}

/** Runs of flash blocks of `bytes` that aren't all erased (0xFF): [start, bytes][]. */
function usedRuns(bytes) {
  const used = (b) => bytes.subarray(b * BLOCK, (b + 1) * BLOCK).some((x) => x !== 0xff);
  const runs = [];
  const blocks = Math.ceil(bytes.length / BLOCK);
  for (let b = 0; b < blocks; b++) {
    if (!used(b)) continue;
    let e = b + 1;
    while (e < blocks && used(e)) e++;
    runs.push([b * BLOCK, bytes.subarray(b * BLOCK, e * BLOCK)]);
    b = e;
  }
  return runs;
}

const hex = (n) => "0x" + n.toString(16);

async function main() {
  const args = parseArgs(process.argv.slice(2));
  if (args.help || !args.board) {
    console.log("Usage: node scripts/host-firmware.mjs --board <ports/b2op/boards folder> [--src <firmware repo>]");
    if (!args.help) process.exit(1);
    return;
  }
  const port = path.join(args.src, "ports/b2op");
  const boardDir = path.join(port, "boards", args.board);
  const build = path.join(port, `build-${args.board}`);
  const read = (p) => fs.readFile(p).catch(() => fail(`Missing ${p}`));
  const readText = async (p) => (await read(p)).toString("utf8");

  const header = await readText(path.join(boardDir, "Board.h"));
  const boardName = cDefine(header, "BOARD_NAME");
  const boardVersion = cDefine(header, "BOARD_VERSION");
  if (!boardName || !boardVersion) fail(`No BOARD_NAME / BOARD_VERSION in ${boardDir}/Board.h`);

  const fwFull = cDefine(await readText(path.join(build, "version_generated.h")), "B2OP_HUB_FW_VERSION") ?? "";
  const fw = fwFull.match(/^v?\d+\.\d+\.\d+/)?.[0];
  if (!fw) fail(`Can't read a version from "${fwFull}" (build-${args.board}/version_generated.h)`);
  if (fw !== fwFull) console.warn(`warning: build is ${fwFull}, not a release; hosting it as ${fw}`);

  const sdk = await readText(path.join(build, "sdkconfig"));
  const chip = (sdkValue(sdk, "IDF_TARGET") ?? "").toUpperCase().replace(/^ESP32(?=S|C|H|P)/, "ESP32-");
  const bootOffset = Number(sdkValue(sdk, "BOOTLOADER_OFFSET_IN_FLASH") ?? "0x0");
  const ptOffset = Number(sdkValue(sdk, "PARTITION_TABLE_OFFSET") ?? "0x8000");
  const csvName = sdkValue(sdk, "PARTITION_TABLE_CUSTOM_FILENAME") ?? "partitions.csv";
  const csvPath = [path.join(boardDir, path.basename(csvName)), path.join(port, csvName)];
  let csv = null;
  for (const p of csvPath) csv ??= await fs.readFile(p, "utf8").catch(() => null);
  if (!csv) fail(`No partition table (${csvPath.join(" or ")})`);
  const parts = partitions(csv);
  const appOffset = parts.factory ?? parts.ota_0;
  if (appOffset === undefined || parts.vfs === undefined) fail("Partition table needs a factory (or ota_0) app and a vfs partition");

  const slug = args.board.replace(/_v\d+(\.\d+)*$/, "");
  const rel = `firmware/${slug}/${boardVersion}`;
  const out = path.join(REPO_ROOT, "public", rel);
  await fs.rm(out, { recursive: true, force: true });
  await fs.mkdir(out, { recursive: true });

  const vfs = usedRuns(await read(path.join(build, "vfs.bin")));
  if (!vfs.length) fail(`build-${args.board}/vfs.bin is empty`);
  const files = [
    ["bootloader.bin", bootOffset, await read(path.join(build, "bootloader/bootloader.bin"))],
    ["partition-table.bin", ptOffset, await read(path.join(build, "partition_table/partition-table.bin"))],
    ["micropython.bin", appOffset, await read(path.join(build, "micropython.bin"))],
    ...vfs.map(([at, bytes], i) => [`vfs-${i}.bin`, parts.vfs + at, bytes]),
  ];
  for (const [name, , bytes] of files) await fs.writeFile(path.join(out, name), bytes);
  const manifest = {
    name: boardName,
    version: fw.replace(/^v/, ""),
    builds: [{ chipFamily: chip, parts: files.map(([p, offset]) => ({ path: p, offset })) }],
  };
  await fs.writeFile(path.join(out, "manifest.json"), JSON.stringify(manifest, null, 2) + "\n");

  const versions = JSON.parse(await fs.readFile(VERSIONS, "utf8"));
  const prev = versions[boardName]?.[boardVersion] ?? {};
  versions[boardName] = { ...versions[boardName], [boardVersion]: { ...prev, latestFwVersion: fw, manifestFile: `/${rel}/manifest.json` } };
  await fs.writeFile(VERSIONS, JSON.stringify(versions, null, 2) + "\n");

  console.log(`${boardName} ${boardVersion}: fw ${fw} → public/${rel}/`);
  for (const [name, offset, bytes] of files) console.log(`  ${name.padEnd(20)} @ ${hex(offset).padEnd(9)} ${bytes.length} B`);
}

await main();
