import { beforeEach, describe, expect, it } from "vitest";
import { splitBlocksHeader, withBlocksHeader, stripBlocksHeader, fileMode, fileHash, normalizeProject, newMultiFileProject } from "../src/project/format";
import { sha256Hex } from "../src/project/assets";
import { mergeEditorSettings, DEFAULT_MONACO_SETTINGS } from "../src/settings/editorSettings";
import { DEFAULT_EDITOR_SETTINGS } from "../src/settings/editorSettings";
import { pythonToBlocks } from "../src/codegen/pythonToBlocks";
import { normalizeRelPath, uniqueName, ancestorDirs } from "../src/project/paths";
import { loadWorkspace, saveProject, loadProject } from "../src/project/storage";
import { projectToZip, zipToProject } from "../src/project/zip";
import { zipSync, strToU8, unzipSync } from "fflate";
import { MockTransport } from "../src/device/sim/mockHub";
import { MANIFEST_FORMAT } from "../src/project/serialize";
import { useApp } from "../src/state/store";
import {
  CancelledError, changedFiles, devicePathFor, devicePathOn, ensureDirs, isFileUnsynced, projectDevices, projectRoot, runProject,
  setReplaceRootConfirm, syncProject, type RootReplaceInfo,
} from "../src/run/deviceSync";
import { connect, disconnectAll } from "../src/run/connections";
import { resolveRunPlan, setRunPlanUi } from "../src/run/runPlan";
import { startHubNameSync } from "../src/run/hubNames";

describe("blocks header", () => {
  const ws = { blocks: { languageVersion: 0, blocks: [{ type: "when_program_starts", x: 1, y: 2 }] } };

  it("round-trips workspace and body", () => {
    const content = withBlocksHeader(ws, "print(1)\n");
    expect(content.split("\n")[0]).toBe("# __blocks__: " + JSON.stringify(ws));
    const s = splitBlocksHeader(content);
    expect(s.workspace).toEqual(ws);
    expect(s.body).toBe("print(1)\n");
    expect(stripBlocksHeader(content)).toBe("print(1)\n");
  });

  it("treats unparsable header as plain content", () => {
    const s = splitBlocksHeader("# __blocks__: {oops\nx = 1");
    expect(s.workspace).toBeNull();
    expect(s.body).toBe("# __blocks__: {oops\nx = 1");
  });

  it("mode defaults from header, explicit mode wins", () => {
    const content = withBlocksHeader(ws, "");
    expect(fileMode({ id: "a", name: "main.py", content })).toBe("blocks");
    expect(fileMode({ id: "a", name: "main.py", content, mode: "python" })).toBe("python");
    expect(fileMode({ id: "a", name: "main.py", content: "x=1" })).toBe("python");
  });

  it("pythonToBlocks ignores the header line", () => {
    const body = "# b2op-hub-blocks v2.0.0\nimport hub\n";
    const withHeader = pythonToBlocks(withBlocksHeader(ws, body));
    const without = pythonToBlocks(body);
    expect(withHeader).toEqual(without);
  });
});

describe("paths", () => {
  it("normalizes relative paths", () => {
    expect(normalizeRelPath("/a//b/./c.py/")).toBe("a/b/c.py");
    expect(normalizeRelPath("a/../b")).toBeNull();
    expect(normalizeRelPath("  ")).toBeNull();
  });
  it("makes unique names before the extension", () => {
    const taken = new Set(["main.py", "main_1.py"]);
    expect(uniqueName("main.py", (c) => taken.has(c))).toBe("main_2.py");
  });
  it("lists ancestor dirs", () => {
    expect(ancestorDirs("a/b/c.py")).toEqual(["a", "a/b"]);
  });
});

describe("settings merge", () => {
  it("fills nested defaults for old stored settings", () => {
    const s = mergeEditorSettings({ showAdvanced: true, monaco: { fontSize: 20 } });
    expect(s.showAdvanced).toBe(true);
    expect(s.darkMode).toBe(DEFAULT_EDITOR_SETTINGS.darkMode);
    expect(s.monaco.fontSize).toBe(20);
    expect(s.monaco.tabSize).toBe(DEFAULT_MONACO_SETTINGS.tabSize);
    expect(s.sidebar.tabOrder).toEqual(["explorer", "projects", "devices", "inspector", "docs", "examples"]);
  });

  it("maps the old SD card / Device tabs onto Devices + Inspector", () => {
    const s = mergeEditorSettings({ sidebar: { side: "left", tabOrder: ["device", "explorer", "sdcard", "docs", "projects", "examples"], hiddenTabs: ["sdcard", "docs"] } });
    expect(s.sidebar.tabOrder).toEqual(["devices", "inspector", "explorer", "docs", "projects", "examples"]);
    // The Inspector stays visible: only one of the two tabs it replaces was hidden.
    expect(s.sidebar.hiddenTabs).toEqual(["docs"]);
    const h = mergeEditorSettings({ sidebar: { side: "left", tabOrder: ["sdcard", "device"], hiddenTabs: ["sdcard", "device", "bogus"] } });
    expect(h.sidebar.hiddenTabs).toEqual(["inspector"]);
  });
});

describe("storage", () => {
  beforeEach(() => localStorage.clear());

  it("migrates the single v3 project into the project index", () => {
    const legacy = {
      format: "b2op-hub-v3",
      version: "3.0.0",
      title: "Old",
      createdAt: "2026-01-01T00:00:00.000Z",
      settings: { liveMode: false },
      files: [{ id: "f1", name: "main.py", content: "print(1)" }, { id: "f2", name: "b.py", content: "" }],
    };
    localStorage.setItem("b2op.project.v3", JSON.stringify(legacy));
    localStorage.setItem("b2op.openFiles", JSON.stringify({ openFileIds: ["f2"], activeFileId: "f2" }));
    const ws = loadWorkspace();
    expect(ws).not.toBeNull();
    expect(ws!.projects).toHaveLength(1);
    expect(ws!.active.title).toBe("Old");
    expect(ws!.active.activeFileId).toBe("f2");
    expect(ws!.active.folders).toEqual([]);
    // Index persisted; legacy key untouched.
    expect(JSON.parse(localStorage.getItem("b2op.projects")!).projects[0].id).toBe(ws!.active.id);
    expect(localStorage.getItem("b2op.project.v3")).not.toBeNull();
    // Second load reads the index, not the legacy key.
    expect(loadWorkspace()!.active.id).toBe(ws!.active.id);
  });

  it("returns null on a fresh install", () => {
    expect(loadWorkspace()).toBeNull();
  });

  it("saves and loads a project by id", () => {
    const p = newMultiFileProject("X", "python");
    saveProject(p);
    expect(loadProject(p.id)?.files[0].name).toBe("main.py");
  });
});

describe("zip", () => {
  it("round-trips files, folders, modes", async () => {
    const p = newMultiFileProject("Zippy", "blocks");
    p.files.push({ id: "x", name: "lib/util.py", content: "def f():\n    pass\n", mode: "python" });
    p.folders = ["empty", "lib"];
    const { project, skipped } = await zipToProject(projectToZip(p), "fallback", sha256Hex);
    expect(skipped).toEqual([]);
    expect(project.title).toBe("Zippy");
    expect(project.files.map((f) => f.name).sort()).toEqual(["lib/util.py", "main.py"]);
    expect(project.files.find((f) => f.name === "main.py")!.mode).toBe("blocks");
    expect(project.folders).toContain("empty");
    expect(project.activeFileId).toBe(project.files.find((f) => f.name === "main.py")!.id);
  });

  it("strips a single top-level folder and skips binary files", async () => {
    const data = zipSync({
      "proj/main.py": new Uint8Array(strToU8("print(1)")),
      "proj/img.bin": new Uint8Array([0xff, 0xfe, 0x00, 0x80]),
    });
    const { project, skipped } = await zipToProject(data, "Imported", sha256Hex);
    expect(project.title).toBe("proj");
    expect(project.files.map((f) => f.name)).toEqual(["main.py"]);
    expect(skipped).toEqual(["img.bin"]);
  });

  it("keeps images as assets on export and import", async () => {
    const png = new Uint8Array([0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 1, 2, 3]);
    const hash = await sha256Hex(png);
    const p = newMultiFileProject("Pics", "python");
    p.files.push({ id: "i", name: "images/logo.png", content: "", asset: { hash, type: "image/png", size: png.length } });
    const zip = projectToZip(p, new Map([[hash, png]]));
    const { project, assets, skipped } = await zipToProject(zip, "x", sha256Hex);
    expect(skipped).toEqual([]);
    const img = project.files.find((f) => f.name === "images/logo.png")!;
    expect(img.asset).toEqual({ hash, type: "image/png", size: png.length });
    expect(img.content).toBe("");
    expect([...assets.get(hash)!]).toEqual([...png]);
    expect(fileHash(img)).toBe(`asset:${hash}`);
    // The original an image was cropped / scaled from travels along (hidden folder + manifest).
    const orig = new Uint8Array([9, 8, 7, 6]);
    const oh = await sha256Hex(orig);
    const withSrc = { ...p, files: p.files.map((f) => (f.asset ? { ...f, asset: { ...f.asset, source: { hash: oh, type: "image/jpeg", size: 4, width: 300, height: 200, crop: { x: 1, y: 2, w: 30, h: 20 } } } } : f)) };
    const back = await zipToProject(projectToZip(withSrc, new Map([[hash, png], [oh, orig]])), "x", sha256Hex);
    expect(back.project.files.map((f) => f.name)).not.toContain(`.b2op-originals/${oh}`);
    expect(back.project.files.find((f) => f.name === "images/logo.png")!.asset!.source).toEqual(withSrc.files.find((f) => f.asset)!.asset!.source);
    expect([...back.assets.get(oh)!]).toEqual([...orig]);
    // Without the bytes the file is left out rather than written empty.
    expect(Object.keys(unzipSync(projectToZip(p)))).not.toContain("images/logo.png");
  });
});

describe("normalizeProject", () => {
  it("rejects unknown formats and fills defaults", () => {
    expect(normalizeProject({ format: "nope" })).toBeNull();
    const p = normalizeProject({ format: "b2op-hub-v3", files: [{ id: "a", name: "main.py", content: "" }] });
    expect(p!.openFileIds).toEqual(["a"]);
    expect(p!.hubs).toEqual([]);
  });

  it("migrates roles: bound ones become hub bindings, the rest wait for a hub", () => {
    localStorage.setItem("b2op.roleBind.P1", JSON.stringify({ r1: "chip:AABBCCDDEEFF", r2: "ble:xyz" }));
    const layout = JSON.stringify({ format: "b2op-remote", version: 1, widgets: [], roles: ["r1", "gone"] });
    const p = normalizeProject({
      format: "b2op-hub", id: "P1",
      files: [{ id: "a", name: "main.py", content: "" }, { id: "b", name: "b.py", content: "" }, { id: "c", name: "ctl.remote", content: layout }],
      targets: [
        { id: "r1", role: "Robot 1", entry: "main.py", board: "Generic ESP32-S3" },
        { id: "r2", role: "Robot 2", entry: "b.py" },
        { id: "r3", role: "Robot 3", entry: "b.py" },
      ],
    })!;
    expect(p.hubs).toEqual([{ chipId: "AABBCCDDEEFF", entry: "main.py" }]);
    expect(p.unassigned).toEqual([{ name: "Robot 2", entry: "b.py" }, { name: "Robot 3", entry: "b.py" }]);
    expect(p.settings.fileBoards).toEqual({ "main.py": "Generic ESP32-S3" });
    const l = JSON.parse(p.files.find((f) => f.id === "c")!.content);
    expect(l.files).toEqual(["main.py"]);
    expect(l.roles).toBeUndefined();
    expect("targets" in p).toBe(false);
    localStorage.removeItem("b2op.roleBind.P1");
  });
});

describe("device sync", () => {
  /** Connect a simulated hub through the app's connect path; returns its key and transport. */
  async function connectHub(opts: ConstructorParameters<typeof MockTransport>[0] = {}) {
    const key = await connect({ kind: "mock", mock: opts });
    if (!key) throw new Error("connect failed");
    const transport = useApp.getState().devices[key].handle.transport as MockTransport;
    return { key, transport };
  }

  beforeEach(async () => {
    await disconnectAll();
    localStorage.clear();
    useApp.setState({ uploads: {}, roleBindings: {} });
    const p = newMultiFileProject("Sync Test", "python");
    p.files[0].content = "print('main')\n";
    p.files.push({ id: "u", name: "lib/util.py", content: "X = 1\n", mode: "python" });
    useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, projects: [] });
  });

  it("maps project files under /sd/<project>/", () => {
    expect(projectRoot("Sync Test")).toBe("/sd/sync_test");
    expect(devicePathFor("Sync Test", "lib/my file.py")).toBe("/sd/sync_test/lib/my_file.py");
  });

  it("uploads all files first, then only changed ones", async () => {
    const { key, transport } = await connectHub();
    const id = useApp.getState().mfp.id;
    const r1 = await syncProject(id, key, { mode: "changed" });
    expect(r1.uploaded).toBe(2);
    expect(new TextDecoder().decode(transport.files["/sd/sync_test/main.py"])).toBe("print('main')\n");
    expect(new TextDecoder().decode(transport.files["/sd/sync_test/lib/util.py"])).toBe("X = 1\n");
    expect(transport.dirs.has("/sd/sync_test/lib")).toBe(true);

    const r2 = await syncProject(id, key, { mode: "changed" });
    expect(r2.uploaded).toBe(0);

    useApp.getState().updateFile("u", "X = 2\n");
    expect(changedFiles(useApp.getState().getProject(id)!, key).map((f) => f.name)).toEqual(["lib/util.py"]);
    const r3 = await syncProject(id, key, { mode: "changed" });
    expect(r3.uploaded).toBe(1);

    const r4 = await syncProject(id, key, { mode: "all" });
    expect(r4.uploaded).toBe(2);
  });

  it("keeps a separate upload record per hub", async () => {
    const a = await connectHub({ name: "A", chipId: "00000000000A" });
    const b = await connectHub({ name: "B", chipId: "00000000000B" });
    expect(a.key).not.toBe(b.key);
    const id = useApp.getState().mfp.id;
    expect((await syncProject(id, a.key, { mode: "changed" })).uploaded).toBe(2);
    expect((await syncProject(id, b.key, { mode: "changed" })).uploaded).toBe(2);
    expect((await syncProject(id, a.key, { mode: "changed" })).uploaded).toBe(0);
    const main = useApp.getState().mfp.files[0];
    expect(isFileUnsynced(id, main, [a.key, b.key])).toBe(false);
    useApp.getState().updateFile(main.id, "print('x')\n");
    expect(isFileUnsynced(id, useApp.getState().mfp.files[0], [b.key])).toBe(true);
  });

  it("refuses the same hub twice", async () => {
    await connectHub({ chipId: "0000000000AA" });
    expect(await connect({ kind: "mock", mock: { chipId: "0000000000AA" } })).toBeNull();
    expect(useApp.getState().deviceOrder).toHaveLength(1);
    expect(useApp.getState().connectionError).toMatch(/already connected/);
  });

  describe("board without an SD card", () => {
    const enc = (t: string) => new TextEncoder().encode(t);
    const text = (b: Uint8Array | undefined) => (b ? new TextDecoder().decode(b) : undefined);
    let asked: RootReplaceInfo[];
    let answer: boolean;
    beforeEach(() => {
      asked = [];
      answer = true;
      setReplaceRootConfirm(async (info) => { asked.push(info); return answer; });
    });

    it("uploads into / without a project folder", async () => {
      const { key, transport } = await connectHub({ board: "generic", files: { "/lib/mpu6050.py": enc("fw") } });
      const id = useApp.getState().mfp.id;
      expect(devicePathOn(key, "Sync Test", "lib/util.py")).toBe("/lib/util.py");
      expect((await syncProject(id, key, { mode: "changed" })).uploaded).toBe(2);
      expect(asked).toHaveLength(0);
      expect(text(transport.files["/main.py"])).toBe("print('main')\n");
      expect(text(transport.files["/lib/util.py"])).toBe("X = 1\n");
      expect(JSON.parse(text(transport.files["/b2op-project.json"])!).id).toBe(id);
      expect(Object.keys(transport.files).some((k) => k.startsWith("/sd"))).toBe(false);
    });

    it("asks before replacing another project, keeping firmware files", async () => {
      const { key, transport } = await connectHub({
        board: "generic",
        files: {
          "/b2op-project.json": enc(JSON.stringify({ format: MANIFEST_FORMAT, id: "other", title: "Other" })),
          "/main.py": enc("old"),
          "/stuff/a.py": enc("a"),
          "/icons/icon_motor.mpy": enc("fw"),
          "/ports_view.mpy": enc("fw"),
          "/lib/mpu6050.mpy": enc("fw"),
          "/lib/mine.py": enc("other project's"),
        },
      });
      transport.dirs.add("/stuff");
      transport.dirs.add("/lib");
      transport.dirs.add("/icons");
      const id = useApp.getState().mfp.id;

      answer = false;
      await expect(syncProject(id, key, { mode: "changed" })).rejects.toBeInstanceOf(CancelledError);
      expect(asked[0]).toMatchObject({ existing: "Other", entries: ["b2op-project.json", "lib/mine.py", "main.py", "stuff/"] });
      expect(text(transport.files["/main.py"])).toBe("old");

      answer = true;
      expect((await syncProject(id, key, { mode: "changed" })).uploaded).toBe(2);
      expect(asked).toHaveLength(2);
      expect(transport.files["/stuff/a.py"]).toBeUndefined();
      expect(transport.dirs.has("/stuff")).toBe(false);
      expect(text(transport.files["/main.py"])).toBe("print('main')\n");
      expect(transport.files["/icons/icon_motor.mpy"]).toBeDefined();
      expect(transport.files["/ports_view.mpy"]).toBeDefined();
      // Firmware files in shared folders stay; the other project's files there go.
      expect(transport.files["/lib/mpu6050.mpy"]).toBeDefined();
      expect(transport.files["/lib/mine.py"]).toBeUndefined();
      expect(transport.dirs.has("/lib")).toBe(true);

      // Its own project: no question, only changes go up.
      expect((await syncProject(id, key, { mode: "changed" })).uploaded).toBe(0);
      expect(asked).toHaveLength(2);
    });

    it("trusts its own manifest on the next connection", async () => {
      const first = await connectHub({ board: "generic", chipId: "0000000000C1" });
      const id = useApp.getState().mfp.id;
      await syncProject(id, first.key, { mode: "changed" });
      const files = { ...first.transport.files };
      await disconnectAll();
      const again = await connectHub({ board: "generic", chipId: "0000000000C1", files });
      expect((await syncProject(id, again.key, { mode: "changed" })).uploaded).toBe(0);
      expect(asked).toHaveLength(0);
    });
  });

  it("runs each bound hub's file on it", async () => {
    const a = await connectHub({ chipId: "00000000000A" });
    const b = await connectHub({ chipId: "00000000000B" });
    const st = useApp.getState();
    st.newFile("", "b.py");
    st.bindHub("00000000000A", "main.py");
    st.bindHub("00000000000B", "b.py");
    const runs: Record<string, string> = {};
    for (const h of [a, b]) {
      const prog = useApp.getState().devices[h.key].handle.program!;
      prog.runFile = async (path) => { runs[h.key] = path; };
    }
    expect(await runProject()).toBe(true);
    expect(runs[a.key]).toBe("/sd/sync_test/main.py");
    expect(runs[b.key]).toBe("/sd/sync_test/b.py");
    // All project files went to both hubs.
    expect(a.transport.files["/sd/sync_test/b.py"]).toBeDefined();
    expect(b.transport.files["/sd/sync_test/lib/util.py"]).toBeDefined();
    expect(projectDevices(useApp.getState().mfp.id).sort()).toEqual([a.key, b.key].sort());
  });

  it("runs only connected bound hubs; unbound ones and offline bindings are skipped", async () => {
    startHubNameSync();
    const a = await connectHub({ chipId: "00000000000A" });
    await connectHub({ chipId: "00000000000B" });
    const st = useApp.getState();
    st.bindHub("00000000000A", "main.py");
    st.bindHub("0000000000FF", "main.py", "Away");
    expect(await resolveRunPlan(useApp.getState().mfp)).toEqual([{ deviceKey: a.key, entry: "main.py" }]);
    // The connected hub's friendly name is saved with its binding.
    expect(useApp.getState().mfp.hubs.find((h) => h.chipId === "00000000000A")!.name).toBe(useApp.getState().devices[a.key].friendlyName);
  });

  it("asks which hub runs main.py when nothing is bound and no hub is active", async () => {
    const a = await connectHub({ chipId: "00000000000A" });
    await connectHub({ chipId: "00000000000B" });
    useApp.getState().setActiveDevice(null);
    const asked: string[] = [];
    setRunPlanUi(async (o) => { asked.push(o.title); return o.choices[0].key; }, async () => {});
    expect(await resolveRunPlan(useApp.getState().mfp)).toEqual([{ deviceKey: a.key, entry: "main.py" }]);
    expect(asked).toHaveLength(1);
    expect(useApp.getState().activeDeviceKey).toBe(a.key);
  });

  it("bindings follow their file when it is renamed", () => {
    const st = useApp.getState();
    const id = st.newFile("", "b.py");
    st.bindHub("00000000000A", "b.py");
    st.updateSettings({ fileBoards: { "b.py": "B2OP Hub" } });
    expect(useApp.getState().renameFile(id, "lib/c.py")).toBeNull();
    expect(useApp.getState().mfp.hubs).toEqual([{ chipId: "00000000000A", entry: "lib/c.py" }]);
    expect(useApp.getState().mfp.settings.fileBoards).toEqual({ "lib/c.py": "B2OP Hub" });
  });

  it("without bound hubs runs main.py on the active hub", async () => {
    await connectHub({ chipId: "00000000000A" });
    const b = await connectHub({ chipId: "00000000000B" });
    useApp.getState().setActiveDevice(b.key);
    expect(await resolveRunPlan(useApp.getState().mfp)).toEqual([{ deviceKey: b.key, entry: "main.py" }]);
  });

  it("a link drop removes the session and moves the active device", async () => {
    const a = await connectHub({ chipId: "00000000000A" });
    const b = await connectHub({ chipId: "00000000000B" });
    expect(useApp.getState().activeDeviceKey).toBe(a.key);
    await a.transport.disconnect();
    expect(useApp.getState().devices[a.key]).toBeUndefined();
    expect(useApp.getState().activeDeviceKey).toBe(b.key);
    expect(useApp.getState().knownDevices).toEqual([]); // simulated hubs aren't remembered
  });

  it("ensureDirs only MKDIRs missing segments and rejects files in the way", async () => {
    const { key, transport } = await connectHub({ files: { "/sd/a/existing.py": new Uint8Array([0x31]) } });
    const files = useApp.getState().devices[key].handle.files!;
    await ensureDirs(files, ["/sd/a/b/c"]);
    expect(transport.dirs.has("/sd/a/b")).toBe(true);
    expect(transport.dirs.has("/sd/a/b/c")).toBe(true);
    await expect(ensureDirs(files, ["/sd/a/existing.py/x"])).rejects.toThrow(/is a file/);
  });
});
