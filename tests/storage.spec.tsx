import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { act, cleanup, fireEvent, render, screen } from "@testing-library/react";
import { newMultiFileProject, normalizeProject, type MultiFileProject } from "../src/project/format";
import { MANIFEST_NAME, ORIGINALS_DIR, entriesToProject, manifestOf, parseManifest, projectToEntries } from "../src/project/serialize";
import { projectToZip, zipToProject } from "../src/project/zip";
import { sha256Hex, memoryAssetBackend, setAssetBackend, storeAssets } from "../src/project/assets";
import { diskChanged, readProjectDir, writeProjectDir, forgetDiskState } from "../src/project/backends/folder";
import { flushSaves } from "../src/project/backends/repo";
import { useApp } from "../src/state/store";
import { connect, disconnectAll } from "../src/run/connections";
import { syncProject } from "../src/run/deviceSync";
import { loadDeviceDirAsProject } from "../src/ui/actions/device";
import { ProjectsTab } from "../src/ui/sidebar/ProjectsTab";
import { moveToWorkspaceFlow } from "../src/ui/actions/storage";
import type { MockTransport } from "../src/device/sim/mockHub";
import { FakeDirHandle, asDir } from "./fakeFs";

const enc = new TextEncoder();

/** Put image bytes into the (memory) asset store. */
const memoryAssetsPut = (...pairs: (string | Uint8Array)[]) => {
  const m = new Map<string, Uint8Array>();
  for (let i = 0; i < pairs.length; i += 2) m.set(pairs[i] as string, pairs[i + 1] as Uint8Array);
  return storeAssets(m);
};
const dec = new TextDecoder();

function sample(): MultiFileProject {
  const p = newMultiFileProject("Robots", "python");
  p.files[0].content = "print('main')\n";
  p.files.push({ id: "b", name: "lib/b.py", content: "B = 1\n", mode: "python" });
  p.folders = ["empty", "lib"];
  p.hubs = [{ chipId: "00000000000A", entry: "main.py", name: "Rex" }, { chipId: "00000000000B", entry: "lib/b.py" }];
  return p;
}

beforeEach(() => {
  setAssetBackend(memoryAssetBackend());
});

describe("serializer (manifest v3)", () => {
  it("round-trips id, hub bindings, modes and folders", async () => {
    const p = sample();
    const { files, emptyDirs } = projectToEntries(p);
    expect(emptyDirs).toEqual(["empty"]);
    const m = parseManifest(files.get(MANIFEST_NAME))!;
    expect(m).toMatchObject({ format: "b2op-project", version: 3, id: p.id, title: "Robots", hubs: p.hubs, modes: { "main.py": "python", "lib/b.py": "python" } });
    const back = (await entriesToProject(files, "x", sha256Hex, { dirs: emptyDirs })).project;
    expect(back.id).toBe(p.id);
    expect(back.hubs).toEqual(p.hubs);
    expect(back.folders).toEqual(["empty", "lib"]);
    expect(back.files.map((f) => [f.name, f.content])).toEqual([["lib/b.py", "B = 1\n"], ["main.py", "print('main')\n"]]);
  });

  it("reads version 1 zip manifests (no id / hubs)", async () => {
    const files = new Map([
      ["main.py", enc.encode("x")],
      [MANIFEST_NAME, enc.encode(JSON.stringify({ format: "b2op-project-zip", version: 1, title: "Old", settings: {}, modes: { "main.py": "blocks" }, folders: [] }))],
    ]);
    const { project } = await entriesToProject(files, "fallback", sha256Hex);
    expect(project.title).toBe("Old");
    expect(project.hubs).toEqual([]);
    expect(project.files[0].mode).toBe("blocks");
  });

  it("keeps hub bindings through a zip export / import", async () => {
    const { project } = await zipToProject(projectToZip(sample()), "x", sha256Hex);
    expect(project.hubs.map((h) => h.entry)).toEqual(["main.py", "lib/b.py"]);
  });

  it("reads version 2 manifests: roles wait for a hub", async () => {
    const files = new Map([
      ["main.py", enc.encode("x")],
      [MANIFEST_NAME, enc.encode(JSON.stringify({ format: "b2op-project", version: 2, id: "old", title: "Old", settings: {}, modes: {}, folders: [], targets: [{ id: "r1", role: "Robot 1", entry: "main.py" }] }))],
    ]);
    const { project } = await entriesToProject(files, "fallback", sha256Hex);
    expect(project.hubs).toEqual([]);
    expect(project.unassigned).toEqual([{ name: "Robot 1", entry: "main.py" }]);
  });

  it("the hub copy leaves the original images out", async () => {
    const p = sample();
    const img = new Uint8Array([1, 2, 3]), orig = new Uint8Array([9, 9, 9, 9]);
    const h = await sha256Hex(img), ho = await sha256Hex(orig);
    p.files.push({ id: "i", name: "pic.png", content: "", asset: { hash: h, type: "image/png", size: 3, source: { hash: ho, type: "image/png", size: 4, width: 2, height: 2 } } });
    const assets = new Map([[h, img], [ho, orig]]);
    expect([...projectToEntries(p, assets).files.keys()]).toContain(`${ORIGINALS_DIR}/${ho}`);
    const hub = projectToEntries(p, assets, { originals: false });
    expect([...hub.files.keys()].some((k) => k.startsWith(ORIGINALS_DIR))).toBe(false);
    expect(manifestOf(p, { originals: false }).sources).toBeUndefined();
  });
});

describe("project folders on disk", () => {
  it("writes the project, reads it back, and writes only what changed", async () => {
    const dir = new FakeDirHandle("robots");
    const p = sample();
    await writeProjectDir(asDir(dir), "k", p);
    expect(dir.paths()).toEqual(["b2op-project.json", "lib/b.py", "main.py"]);
    expect(dir.children.has("empty")).toBe(true);

    const r = await readProjectDir(asDir(dir), "k", { idFallback: "fallback" });
    expect(r.project.id).toBe(p.id);
    expect(r.newId).toBe(false);
    expect(r.project.hubs).toEqual(p.hubs);

    const before = (dir.children.get("main.py") as unknown as { lastModified: number }).lastModified;
    const libBefore = ((dir.children.get("lib") as FakeDirHandle).children.get("b.py") as unknown as { lastModified: number }).lastModified;
    await writeProjectDir(asDir(dir), "k", { ...p, files: p.files.map((f) => (f.name === "main.py" ? { ...f, content: "print(2)\n" } : f)) });
    expect(dir.read("main.py")).toBe("print(2)\n");
    expect((dir.children.get("main.py") as unknown as { lastModified: number }).lastModified).not.toBe(before);
    expect(((dir.children.get("lib") as FakeDirHandle).children.get("b.py") as unknown as { lastModified: number }).lastModified).toBe(libBefore);
  });

  it("removes files the project dropped, never files it didn't write", async () => {
    const dir = new FakeDirHandle("robots");
    await dir.put(".git/HEAD", "ref");
    await dir.put("notes.txt", "mine");
    const p = sample();
    await readProjectDir(asDir(dir), "k2", { idFallback: "f" }); // knows notes.txt now, but didn't write it…
    forgetDiskState("k2"); // …start from a clean state: only what the editor writes counts
    await writeProjectDir(asDir(dir), "k2", p);
    await writeProjectDir(asDir(dir), "k2", { ...p, files: p.files.filter((f) => f.name !== "lib/b.py") });
    expect(dir.read("lib/b.py")).toBeUndefined();
    expect(dir.read("notes.txt")).toBe("mine");
    expect(dir.read(".git/HEAD")).toBe("ref");
  });

  it("skips hidden folders and caches when reading, and uses the fallback id without a manifest", async () => {
    const dir = new FakeDirHandle("plain");
    await dir.put("main.py", "print(1)");
    await dir.put("__pycache__/main.cpython.pyc", "\u0000");
    await dir.put(".git/config", "x");
    const r = await readProjectDir(asDir(dir), "k3", { idFallback: "fs:plain" });
    expect(r.project.id).toBe("fs:plain");
    expect(r.newId).toBe(true);
    expect(r.project.title).toBe("plain");
    expect(r.project.files.map((f) => f.name)).toEqual(["main.py"]);
  });

  it("notices files changed outside the editor", async () => {
    const dir = new FakeDirHandle("robots");
    await writeProjectDir(asDir(dir), "k4", sample());
    expect(await diskChanged(asDir(dir), "k4")).toBe(false);
    await dir.put("main.py", "edited elsewhere");
    expect(await diskChanged(asDir(dir), "k4")).toBe(true);
  });
});

describe("workspace in the store", () => {
  let ws: FakeDirHandle;

  beforeEach(async () => {
    localStorage.clear();
    ws = new FakeDirHandle("my-projects");
    await ws.put("alpha/main.py", "print('a')\n");
    await ws.put("beta/b2op-project.json", JSON.stringify({ format: "b2op-project", version: 2, id: "beta-id", title: "Beta", settings: {}, modes: {}, folders: [] }));
    await ws.put("beta/main.py", "print('b')\n");
    await ws.put("not-a-project/readme.txt", "x");
  });

  afterEach(async () => {
    for (const r of useApp.getState().folderRoots) await useApp.getState().forgetRoot(r.id);
  });

  it("lists project subfolders, opens one and saves edits back to disk", async () => {
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    const metas = useApp.getState().projects.filter((m) => m.source?.kind === "workspace");
    expect(metas.map((m) => m.title).sort()).toEqual(["Beta", "alpha"]);
    expect(metas.find((m) => m.title === "Beta")!.id).toBe("beta-id");

    expect(await useApp.getState().switchProject("beta-id")).toBe(true);
    expect(useApp.getState().mfp.files[0].content).toBe("print('b')\n");
    useApp.getState().updateFile(useApp.getState().mfp.files[0].id, "print('changed')\n");
    useApp.getState().persist();
    await flushSaves();
    expect(ws.read("beta/main.py")).toBe("print('changed')\n");
    expect(useApp.getState().folderRoots.find((r) => r.id === rootId)?.status).toBe("ready");
  });

  it("creates new projects as subfolders and deletes them from disk", async () => {
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    const id = await useApp.getState().createProject("Gamma Ray", "python", { kind: "workspace", rootId });
    await flushSaves();
    expect(ws.read("gamma_ray/main.py")).toBeDefined();
    expect(parseManifest(enc.encode(ws.read("gamma_ray/b2op-project.json")!))?.id).toBe(id);
    await useApp.getState().deleteProject(id);
    expect(ws.children.has("gamma_ray")).toBe(false);
    expect(useApp.getState().projects.some((m) => m.id === id)).toBe(false);
  });

  it("reloads the open project when its files change on disk, or reports a conflict", async () => {
    await useApp.getState().addRoot(asDir(ws), "workspace");
    await useApp.getState().switchProject("beta-id");
    await ws.put("beta/main.py", "print('outside')\n");
    expect(await useApp.getState().checkDiskChanges()).toBe("reloaded");
    expect(useApp.getState().mfp.files.find((f) => f.name === "main.py")?.content).toBe("print('outside')\n");

    useApp.getState().updateFile(useApp.getState().mfp.files[0].id, "print('mine')\n");
    await ws.put("beta/main.py", "print('outside again')\n");
    expect(await useApp.getState().checkDiskChanges()).toBe("conflict");
  });

  it("forgetting the folder moves off its project and leaves the disk alone", async () => {
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    await useApp.getState().switchProject("beta-id");
    await useApp.getState().forgetRoot(rootId);
    expect(useApp.getState().mfp.id).not.toBe("beta-id");
    expect(useApp.getState().projects.some((m) => m.source?.kind === "workspace")).toBe(false);
    expect(ws.read("beta/main.py")).toBe("print('b')\n");
  });

  it("Projects tab lists the workspace and its projects", async () => {
    render(<ProjectsTab />);
    await act(async () => { await useApp.getState().addRoot(asDir(ws), "workspace"); });
    expect(screen.getByText("my-projects")).toBeTruthy();
    expect(screen.getByText("Beta")).toBeTruthy();
    cleanup();
  });
});

describe("hub storage", () => {
  afterEach(async () => { await disconnectAll(); });

  it("uploads the manifest and loads the project back with its hub bindings", async () => {
    localStorage.clear();
    const p = sample();
    useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, projects: [], uploads: {} });
    const key = (await connect({ kind: "mock", mock: { chipId: "00000000000A" } }))!;
    const r = await syncProject(p.id, key, { mode: "changed" });
    expect(r.uploaded).toBe(2);
    const t = useApp.getState().devices[key].handle.transport as MockTransport;
    const m = parseManifest(t.files["/sd/robots/b2op-project.json"]);
    expect(m?.hubs?.map((x) => x.chipId)).toEqual(["00000000000A", "00000000000B"]);
    // Unchanged manifest: not sent again.
    const before = t.files["/sd/robots/b2op-project.json"];
    await syncProject(p.id, key, { mode: "changed" });
    expect(t.files["/sd/robots/b2op-project.json"]).toBe(before);

    useApp.setState({ projects: [] });
    const id = await loadDeviceDirAsProject(key, "/sd/robots", { kind: "local" });
    const back = useApp.getState().getProject(id!)!;
    expect(back.hubs.map((x) => x.entry)).toEqual(["main.py", "lib/b.py"]);
    expect(back.files.map((f) => f.name).sort()).toEqual(["lib/b.py", "main.py"]);
    expect(dec.decode(t.files["/sd/robots/main.py"])).toBe("print('main')\n");
  });

  it("names bound files in the hub's manifest as they are on the hub", async () => {
    localStorage.clear();
    const p = sample();
    p.files.push({ id: "s", name: "my robot.py", content: "x = 1\n", mode: "python" });
    p.hubs = [{ chipId: "00000000000A", entry: "my robot.py" }];
    useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, projects: [], uploads: {} });
    const key = (await connect({ kind: "mock", mock: { chipId: "00000000000A" } }))!;
    await syncProject(p.id, key, { mode: "changed" });
    const t = useApp.getState().devices[key].handle.transport as MockTransport;
    expect(parseManifest(t.files["/sd/robots/b2op-project.json"])?.hubs).toEqual([{ chipId: "00000000000A", entry: "my_robot.py" }]);
    expect(t.files["/sd/robots/my_robot.py"]).toBeDefined();
  });

  it("loads a board's root without the firmware's own files", async () => {
    localStorage.clear();
    useApp.setState({ projects: [], uploads: {} });
    const enc = (s: string) => new TextEncoder().encode(s);
    const key = (await connect({ kind: "mock", mock: { board: "generic", files: {
      "/main.py": enc("print('hi')\n"),
      "/lib/util.py": enc("X = 1\n"),
      "/lib/mpu6050.mpy": enc("fw"),
      "/icons/icon_motor.mpy": enc("fw"),
      "/ports_view.mpy": enc("fw"),
    } } }))!;
    const t = useApp.getState().devices[key].handle.transport as MockTransport;
    t.dirs.add("/lib");
    t.dirs.add("/icons");
    const id = await loadDeviceDirAsProject(key, "/", { kind: "local" });
    const back = useApp.getState().getProject(id!)!;
    expect(back.files.map((f) => f.name).sort()).toEqual(["lib/util.py", "main.py"]);
    expect(back.folders ?? []).not.toContain("icons");
  });
});

describe("moving projects into a workspace", () => {
  let ws: FakeDirHandle, other: FakeDirHandle;

  beforeEach(async () => {
    localStorage.clear();
    ws = new FakeDirHandle("ws");
    other = new FakeDirHandle("other");
    await other.put("old/main.py", "print('old')\n");
    const p = sample();
    useApp.setState({ uploads: {}, roleBindings: {} });
    // A browser project to move (open), plus another one.
    useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, projects: [] });
    useApp.getState().persist();
  });

  afterEach(async () => {
    for (const r of useApp.getState().folderRoots) await useApp.getState().forgetRoot(r.id);
  });

  it("moves the open browser project: same id, upload records and hub bindings follow, browser copy gone", async () => {
    const id = useApp.getState().mfp.id;
    useApp.getState().recordUpload(id, "chip:A", { "main.py": "h" });
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    expect(await useApp.getState().moveProjectTo(id, { kind: "workspace", rootId })).toBe(id);
    expect(ws.read("robots/main.py")).toBe("print('main')\n");
    expect(parseManifest(enc.encode(ws.read("robots/b2op-project.json")!))?.id).toBe(id);
    expect(localStorage.getItem(`b2op.project.${id}`)).toBeNull();
    expect(useApp.getState().sourceOf(id)).toEqual({ kind: "workspace", rootId, dir: "robots" });
    expect(useApp.getState().mfp.id).toBe(id);
    expect(useApp.getState().uploadsFor(id)["chip:A"]).toEqual({ "main.py": "h" });
    expect(useApp.getState().mfp.hubs).toEqual(sample().hubs);
    // Later edits go to the workspace folder.
    useApp.getState().updateFile(useApp.getState().mfp.files[0].id, "print('later')\n");
    useApp.getState().persist();
    await flushSaves();
    expect(ws.read("robots/main.py")).toBe("print('later')\n");
  });

  it("copies with a new id and leaves the original", async () => {
    const id = useApp.getState().mfp.id;
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    const copyId = await useApp.getState().moveProjectTo(id, { kind: "workspace", rootId }, true);
    await flushSaves();
    expect(copyId).not.toBe(id);
    expect(useApp.getState().sourceOf(id)).toEqual({ kind: "local" });
    expect(ws.read("robots_2/main.py") ?? ws.read("robots/main.py")).toBe("print('main')\n");
  });

  it("moves between workspaces (removing the old folder) and ignores a move into its own workspace", async () => {
    const otherId = await useApp.getState().addRoot(asDir(other), "workspace");
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    const meta = useApp.getState().projects.find((m) => m.source?.kind === "workspace" && m.source.rootId === otherId)!;
    expect(await useApp.getState().moveProjectTo(meta.id, { kind: "workspace", rootId: otherId })).toBeNull();
    expect(await useApp.getState().moveProjectTo(meta.id, { kind: "workspace", rootId })).toBe(meta.id);
    expect(other.children.has("old")).toBe(false);
    expect(ws.read("old/main.py")).toBe("print('old')\n");
  });

  it("a project folder opened on its own leaves the list; its files stay", async () => {
    const solo = new FakeDirHandle("solo");
    await solo.put("main.py", "print('solo')\n");
    const soloId = await useApp.getState().addRoot(asDir(solo), "folder");
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    const meta = useApp.getState().projects.find((m) => m.source?.kind === "folder")!;
    await useApp.getState().moveProjectTo(meta.id, { kind: "workspace", rootId });
    expect(ws.read("solo/main.py")).toBe("print('solo')\n");
    expect(solo.read("main.py")).toBe("print('solo')\n");
    expect(useApp.getState().folderRoots.some((r) => r.id === soloId)).toBe(false);
  });

  it("dragging a project row onto a workspace moves it", async () => {
    const id = useApp.getState().mfp.id;
    await useApp.getState().addRoot(asDir(ws), "workspace");
    render(<ProjectsTab />);
    const data = new Map<string, string>();
    const dataTransfer = {
      setData: (t: string, v: string) => data.set(t, v), getData: (t: string) => data.get(t) ?? "",
      get types() { return [...data.keys()]; }, effectAllowed: "", dropEffect: "",
    };
    const rowEl = screen.getByText("Robots").closest("[draggable]")!;
    const zone = screen.getByText("ws").closest("[style]")!.parentElement!.parentElement!;
    fireEvent.dragStart(rowEl, { dataTransfer });
    fireEvent.dragOver(zone, { dataTransfer });
    expect(screen.getByText(/Drop to move here/)).toBeTruthy();
    await act(async () => { fireEvent.drop(zone, { dataTransfer }); await flushSaves(); });
    await act(async () => { await new Promise((r) => setTimeout(r, 0)); await flushSaves(); });
    expect(useApp.getState().sourceOf(id).kind).toBe("workspace");
    expect(ws.read("robots/main.py")).toBe("print('main')\n");
    cleanup();
  });
});

describe("move progress", () => {
  afterEach(async () => {
    cleanup();
    for (const r of useApp.getState().folderRoots) await useApp.getState().forgetRoot(r.id);
  });

  it("shows a spinner on the project and the target workspace while it moves, then clears it", async () => {
    localStorage.clear();
    const p = sample();
    useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, projects: [], projectOps: {} });
    useApp.getState().persist();
    const ws = new FakeDirHandle("ws");
    // Hold the write until released, to look at the UI mid-move.
    let release!: () => void;
    const gate = new Promise<void>((r) => { release = r; });
    const orig = ws.getDirectoryHandle.bind(ws);
    ws.getDirectoryHandle = async (name, opts) => { await gate; return orig(name, opts); };
    const rootId = await useApp.getState().addRoot(asDir(ws), "workspace");
    render(<ProjectsTab />);

    let done!: Promise<void>;
    act(() => { done = moveToWorkspaceFlow(p.id, rootId); });
    expect(screen.getByLabelText("Moving")).toBeTruthy();
    expect(screen.getByText("Moving to ws…")).toBeTruthy();
    expect(screen.getByLabelText("Writing to the folder")).toBeTruthy();

    await act(async () => { release(); await done; });
    expect(screen.queryByLabelText("Moving")).toBeNull();
    expect(useApp.getState().projectOps).toEqual({});
    expect(useApp.getState().sourceOf(p.id).kind).toBe("workspace");
  });
});

describe("Projects tab clicks", () => {
  afterEach(() => cleanup());

  it("a click only selects; double-click or Enter opens", async () => {
    localStorage.clear();
    const a = sample();
    const b = { ...newMultiFileProject("Other", "python"), id: "other-id" };
    useApp.setState({ mfp: a, openFileIds: [a.files[0].id], activeFileId: a.files[0].id, projects: [], projectOps: {} });
    useApp.getState().persist();
    await useApp.getState().importProject(b, false);
    const otherId = useApp.getState().projects.find((m) => m.title === "Other")!.id;
    render(<ProjectsTab />);
    const row = screen.getByText("Other").closest("[aria-selected]")!;
    fireEvent.click(row);
    expect(row.getAttribute("aria-selected")).toBe("true");
    expect(useApp.getState().mfp.id).toBe(a.id);
    await act(async () => { fireEvent.doubleClick(row); await new Promise((r) => setTimeout(r, 0)); });
    expect(useApp.getState().mfp.id).toBe(otherId);
    const back = screen.getByText("Robots").closest("[aria-selected]")!;
    await act(async () => { fireEvent.keyDown(back, { key: "Enter" }); await new Promise((r) => setTimeout(r, 0)); });
    expect(useApp.getState().mfp.id).toBe(a.id);
  });
});

describe(".b2op-originals is not a project folder", () => {
  it("is left out when reading a folder and from stored projects", async () => {
    const dir = new FakeDirHandle("pics");
    const p = sample();
    const img = new Uint8Array([1, 2, 3]), orig = new Uint8Array([4, 5, 6, 7]);
    const h = await sha256Hex(img), ho = await sha256Hex(orig);
    await memoryAssetsPut(h, img, ho, orig);
    p.files.push({ id: "i", name: "pic.png", content: "", asset: { hash: h, type: "image/png", size: 3, source: { hash: ho, type: "image/png", size: 4, width: 2, height: 2 } } });
    await writeProjectDir(asDir(dir), "orig", p);
    expect(dir.children.has(".b2op-originals")).toBe(true);
    const r = await readProjectDir(asDir(dir), "orig", { idFallback: "x" });
    expect(r.project.folders.some((f) => f.startsWith(".b2op-originals"))).toBe(false);
    expect(r.project.files.find((f) => f.name === "pic.png")?.asset?.source?.hash).toBe(ho);
    expect(normalizeProject({ ...p, folders: ["lib", ".b2op-originals", ".b2op-originals/x"] })!.folders).toEqual(["lib"]);
  });
});
