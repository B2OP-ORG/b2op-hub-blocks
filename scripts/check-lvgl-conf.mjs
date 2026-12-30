#!/usr/bin/env node
// Checks that the desktop app's LVGL draws like the firmware's: the same LVGL release
// (desktop/third_party/lvgl and the firmware's lv_binding_micropython/lvgl submodule), and an
// lv_conf.h (desktop/third_party/lvgl_conf/lv_conf.h) whose options differ from the firmware's
// only where the PC needs it.
//
//   node scripts/check-lvgl-conf.mjs [--fw <path-to-b2op-hub-micropython>] [--require]
//
// Without the firmware sources it says so and succeeds, unless --require is given.

import { existsSync, readFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const args = process.argv.slice(2);
const fwArg = args.indexOf("--fw");
const fw = resolve(root, fwArg >= 0 ? args[fwArg + 1] : "../b2op-hub-micropython");
const require = args.includes("--require");

/** Options the PC copy may change; null = the copy leaves it undefined. */
const ALLOWED = {
  LV_USE_STDLIB_MALLOC: "LV_STDLIB_CLIB",
  LV_ASSERT_HANDLER_INCLUDE: "<stdlib.h>",
  LV_ASSERT_HANDLER: "abort();",
  LV_ENABLE_GLOBAL_CUSTOM: "0",
  "LV_GC_INIT()": null,
  "LV_GC_DEINIT()": null,
  LV_LOG_PRINT_CB: null,
};

/** `#define NAME value` lines (comments removed); a name defined twice keeps every value. */
function defines(path) {
  const text = readFileSync(path, "utf8").replace(/\/\*[\s\S]*?\*\//g, "").replace(/\/\/.*$/gm, "");
  const out = new Map();
  for (const m of text.matchAll(/^\s*#\s*define\s+([A-Za-z_]\w*)(\([^)]*\))?[ \t]*(.*)$/gm)) {
    const name = m[1] + (m[2] ?? "");
    const value = m[3].trim().replace(/\s+/g, " ");
    out.set(name, [...(out.get(name) ?? []), value]);
  }
  return out;
}

/** "9.3.0" from an LVGL tree's lv_version.h. */
function version(lvgl) {
  const text = readFileSync(join(lvgl, "lv_version.h"), "utf8");
  const part = (n) => text.match(new RegExp(`#define\\s+LVGL_VERSION_${n}\\s+(\\d+)`))?.[1];
  return `${part("MAJOR")}.${part("MINOR")}.${part("PATCH")}`;
}

const problems = [];
const desktopConf = join(root, "desktop/third_party/lvgl_conf/lv_conf.h");
const desktopLvgl = join(root, "desktop/third_party/lvgl");
const fwBinding = join(fw, "modules/lv_binding_micropython");

if (!existsSync(join(fwBinding, "lv_conf.h"))) {
  const message = `Firmware sources not found at ${fw}: LVGL version and options not compared.`;
  if (require) {
    console.error(message);
    process.exit(1);
  }
  console.log(message);
  process.exit(0);
}

const confVersion = readFileSync(desktopConf, "utf8").match(/Configuration file for v(\d+\.\d+\.\d+)/)?.[1];
const fwVersion = version(join(fwBinding, "lvgl"));
if (confVersion !== fwVersion) problems.push(`lv_conf.h is for LVGL ${confVersion}, the firmware uses ${fwVersion}`);
if (existsSync(join(desktopLvgl, "lv_version.h"))) {
  const desktopVersion = version(desktopLvgl);
  if (desktopVersion !== fwVersion) problems.push(`desktop/third_party/lvgl is LVGL ${desktopVersion}, the firmware uses ${fwVersion}`);
} else {
  problems.push("desktop/third_party/lvgl is empty. Run: git submodule update --init --depth 1");
}

const ours = defines(desktopConf);
const theirs = defines(join(fwBinding, "lv_conf.h"));
for (const name of new Set([...ours.keys(), ...theirs.keys()])) {
  const a = ours.get(name);
  const b = theirs.get(name);
  if (name in ALLOWED) {
    const want = ALLOWED[name];
    const ok = want === null ? a === undefined : a?.length === 1 && a[0] === want;
    if (!ok) problems.push(`${name}: the desktop copy should have ${want === null ? "no definition" : want}, has ${a?.join(" | ") ?? "none"}`);
    continue;
  }
  if (JSON.stringify(a) !== JSON.stringify(b)) {
    problems.push(`${name}: firmware ${b?.join(" | ") ?? "(not defined)"}, desktop ${a?.join(" | ") ?? "(not defined)"}`);
  }
}

if (problems.length) {
  console.error("The desktop app's LVGL differs from the firmware's:");
  for (const p of problems) console.error(`  ${p}`);
  console.error("Update desktop/third_party/lvgl and lvgl_conf/lv_conf.h together with the firmware.");
  process.exit(1);
}
console.log(`LVGL ${fwVersion}: version and ${theirs.size} options match the firmware.`);
