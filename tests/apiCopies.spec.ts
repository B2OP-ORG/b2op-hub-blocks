// @vitest-environment node
// Copies of the hub's Python names inside the editor, against the stubs
// (src/lsp/stubs/files), which come from the firmware repo.
import { existsSync, promises as fs } from "node:fs";
import os from "node:os";
import path from "node:path";
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { COLOR_OPTIONS } from "../src/blocks/defs/hub";
import { LPF2_TO_RGB } from "../src/blocks/generators/lvgl";
import { apiModules, isPublic, TITLES } from "../src/docs/apiModel";
import { parseStub, type ApiClass, type ApiMember } from "../src/docs/stubParser";
// @ts-expect-error plain JS build script without types
import { DEFAULT_SRC, buildCopies, findDifferences, writeCopies } from "../scripts/sync-fw.mjs";

const mods = apiModules();
const publicNames = (members: ApiMember[]) => members.map((m) => m.name).filter(isPublic);
const classOf = (module: string, name: string) =>
  mods.get(module)!.members.find((m): m is ApiClass => m.kind === "class" && m.name === name)!;

describe("sync-fw", () => {
  let dir: string, src: string;
  const put = async (file: string, text: string) => {
    await fs.mkdir(path.dirname(path.join(src, file)), { recursive: true });
    await fs.writeFile(path.join(src, file), text);
  };
  beforeEach(async () => {
    dir = await fs.mkdtemp(path.join(os.tmpdir(), "sync-fw-"));
    src = path.join(dir, "fw");
    await put("stubs/hub/__init__.pyi", "a: int\n");
    await put("modules/Lpf2/stubs/lpf2/color.pyi", "RED: int\n");
    await put("typings/time.pyi", "x: int\n");
    await put("ports/b2op/fs/lib/util.py", "pass\n");
    await put("ports/b2op/fs/lib/__pycache__/util.pyc", "no");
    await put("ports/b2op/fs/main.py", "pass\n");
    const entry = (name: string, value: number, since = "1.0") => [{ name, value, since, direction: "both", payload: "empty", text: "``x``" }];
    await put("docs/source/hub/protocol_ids.json", JSON.stringify({
      version: "1.2.0", frameMagic: 0x7E, seqUnsolicited: 0xFF, flags: entry("NO_ACK", 1), kinds: entry("HELLO_REQ", 1, "1.2"),
      commands: entry("GPIO_READ", 0x25), remoteOps: entry("SET", 2), trashOps: entry("PUT", 1), liveOps: entry("WATCH", 1),
      liveFields: entry("PORT_TYPE", 4),
    }));
  });
  afterEach(() => fs.rm(dir, { recursive: true }));

  it("copies, notices changes, and cleans up", async () => {
    const root = path.join(dir, "editor");
    let files: Map<string, Buffer> = await buildCopies(src, { overlay: path.join(dir, "none") });
    expect([...files.keys()].sort()).toEqual([
      "desktop/src/device/include/device/ProtocolIds.h", "src/device/firmwareFs.json",
      "src/device/protocol/ids.ts", "src/device/protocol/protocolIds.json", "src/lsp/stubs/files/hub/__init__.pyi", "src/lsp/stubs/files/lib/util.py",
      "src/lsp/stubs/files/lpf2/color.pyi", "src/lsp/stubs/files/main.py", "src/lsp/stubs/files/typings/time.pyi",
    ]);
    expect(JSON.parse(files.get("src/device/firmwareFs.json")!.toString()).files).toEqual(["/lib/util.mpy", "/lib/util.py", "/main.py"]);
    expect(files.get("src/device/protocol/ids.ts")!.toString()).toContain("  HELLO_REQ: 0x01,\n");
    const header = files.get("desktop/src/device/include/device/ProtocolIds.h")!.toString();
    expect(header).toContain('    X(HelloReq, 0x01, "HELLO_REQ", 2)');
    expect(header).toContain("kReserved = 0xFE;");
    await writeCopies(files, root);
    expect(await findDifferences(files, root)).toEqual([]);

    await put("stubs/hub/__init__.pyi", "b: int\n");
    await fs.rm(path.join(src, "ports/b2op/fs/lib"), { recursive: true });
    files = await buildCopies(src, { overlay: path.join(dir, "none") });
    expect(await findDifferences(files, root)).toEqual([
      "out of date: src/lsp/stubs/files/hub/__init__.pyi", "out of date: src/device/firmwareFs.json",
      "not in the firmware repo: src/lsp/stubs/files/lib/util.py",
    ]);
    await writeCopies(files, root);
    expect(await findDifferences(files, root)).toEqual([]);
    expect(existsSync(path.join(root, "src/lsp/stubs/files/lib"))).toBe(false);
  });

  it("refuses a firmware repo without the protocol numbers", async () => {
    await fs.rm(path.join(src, "docs"), { recursive: true });
    await expect(buildCopies(src)).rejects.toThrow(/protocol_ids\.json/);
  });

  it("refuses a firmware repo without one of the folders", async () => {
    await fs.rm(path.join(src, "typings"), { recursive: true });
    await fs.rm(path.join(src, "modules/Lpf2/stubs"), { recursive: true });
    await expect(buildCopies(src)).rejects.toThrow(/lpf2 \(check out[^]*typings \(git ignores/);
  });

  it.skipIf(!existsSync(path.join(DEFAULT_SRC, "typings")))("has been run after the last change of the firmware's stubs", async () => {
    expect(await findDifferences(await buildCopies(DEFAULT_SRC)), "run: npm run sync-fw").toEqual([]);
  });
});

it("every module of the reference has a title, and every title a module", () => {
  expect([...mods.keys()].sort()).toEqual(Object.keys(TITLES).sort());
});

it("the colour block and the RGB table have the colours of lpf2.color", () => {
  const colors = publicNames(mods.get("lpf2.color")!.members).filter((n) => n !== "NUM_COLORS").sort();
  expect(COLOR_OPTIONS.map(([, value]) => value).sort()).toEqual(colors);
  expect(Object.keys(LPF2_TO_RGB).sort()).toEqual(colors);
});

describe("live mode's Python modules", () => {
  /** Names in the stubs that live mode lacks, and why. */
  const LACKS: Record<string, string> = {
    "hub.ports.A": "ports come from the board profile", "hub.ports.B": "same", "hub.ports.C": "same",
    "hub.ports.D": "same", "hub.ports.E": "same", "hub.ports.F": "same",
    "lpf2.port_expander.port_num": "port expanders are not available in live mode",
    "remote.Value": "a type for annotations",
  };
  const sources = import.meta.glob("../src/run/live/py/{hub,lpf2,remote}{.py,/*.py}", {
    query: "?raw", import: "default", eager: true,
  }) as Record<string, string>;
  const live = Object.fromEntries(Object.entries(sources).map(([file, source]) =>
    [file.replace("../src/run/live/py/", "").replace(/(\/__init__)?\.py$/, "").replaceAll("/", "."), source]));

  /** Names in quotes: those a module-level __getattr__ or a tuple like _ENUMS handles. */
  const quoted = (code: string) => [...code.matchAll(/"([A-Za-z]\w*)"/g)].map((m) => m[1]);
  const tuple = (module: string, name: string) => quoted(new RegExp(`^ *${name} = \\(([^)]*)\\)`, "m").exec(live[module])![1]);

  it("are found", () => {
    expect(Object.keys(live)).toEqual(expect.arrayContaining(["hub", "hub.imu", "lpf2", "lpf2.devices", "remote"]));
  });

  it("know every name of the stubs, and no others", () => {
    const missing: string[] = [], unknown: string[] = [];
    for (const [name, mod] of mods) {
      const source = live[name];
      if (source === undefined) {
        // An enumeration: its values come from the hub.
        const [parent, last] = [name.slice(0, name.lastIndexOf(".")), name.slice(name.lastIndexOf(".") + 1)];
        const known = parent === "lpf2.port_num" ? tuple("lpf2", "_PORT_NUMS")
          : live[parent] !== undefined ? [...quoted(live[parent]), ...publicNames(parseStub(live[parent], parent, true).members)] : [last];
        if (!known.includes(last)) missing.push(name);
        continue;
      }
      const parsed = parseStub(source, name, true);
      // Not here at all, or whatever name is asked for goes to the hub.
      const whole = /^raise ImportError/m.test(source) || /HubRef\("[\w.]+\." \+ name\)/.test(source) || /for k in dir\(b\)/.test(source);
      const own = publicNames(parsed.members);
      const getattr = /^def __getattr__[^]*?(?=^\S|(?![^]))/m.exec(source)?.[0] ?? "";
      const constants = [...source.matchAll(/^_[A-Z_]+ = [({][^)}]*[)}]/gm)].map((m) => m[0]).join("\n");
      const has = new Set([...own, ...Object.keys(parsed.imports), ...quoted(getattr), ...quoted(constants)]);
      const wanted = publicNames(mod.members);
      if (!whole) missing.push(...wanted.filter((n) => !has.has(n)).map((n) => `${name}.${n}`));
      unknown.push(...own.filter((n) => !wanted.includes(n) && !mods.has(`${name}.${n}`)).map((n) => `${name}.${n}`));
    }
    expect(missing.sort()).toEqual(Object.keys(LACKS).sort());
    expect(unknown).toEqual([]);
  });

  it("name enumerations that exist", () => {
    for (const name of tuple("lpf2", "_ENUMS")) {
      expect(mods.has(`lpf2.${name}`) || classOf("lpf2", name), name).toBeTruthy();
    }
    expect(tuple("lpf2", "_PORT_NUMS").map((n) => `lpf2.port_num.${n}`).sort()).toEqual([...mods.get("lpf2.port_num")!.children].sort());
  });

  it("have the methods of the stubs' classes", () => {
    const liveClasses = (module: string) =>
      new Map(parseStub(live[module], module, true).members.filter((m): m is ApiClass => m.kind === "class").map((c) => [c.name, c]));
    const port = new Set([...publicNames(classOf("lpf2", "port").members), ...publicNames(classOf("lpf2.local", "port").members)]);
    expect(publicNames(liveClasses("lpf2").get("port")!.members).sort()).toEqual([...port].sort());
    expect(tuple("lpf2", "_MODE_FIELDS").sort()).toEqual(publicNames(classOf("lpf2", "mode").members).sort());

    // Device objects pass every method on to the hub, so only the special ones can be wrong.
    const devices = liveClasses("lpf2.devices");
    const inStubs = mods.get("lpf2.devices")!.members.filter((m) => m.kind === "class" && isPublic(m.name));
    expect([...devices.keys()].filter(isPublic).sort()).toEqual(inStubs.map((m) => m.name).sort());
    for (const cls of inStubs) {
      const methods = publicNames((cls as ApiClass).members);
      expect(methods, cls.name).toEqual(expect.arrayContaining(publicNames(devices.get(cls.name)!.members)));
    }
    const motor = publicNames(classOf("lpf2.devices", "encoder_motor").members);
    expect(motor).toEqual(expect.arrayContaining(tuple("lpf2.devices", "_MOTOR")));
    expect([...port]).toEqual(expect.arrayContaining(tuple("lpf2.devices", "_MOTOR")));
  });
});
