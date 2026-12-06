import { beforeEach, describe, expect, it } from "vitest";
import {
  APP_VERSION, majorMinor, nearestDeployed, projectCompat, stampVersion,
} from "../src/version/versions";
import { LEGACY_MFP_FORMAT, MFP_FORMAT, newMultiFileProject, normalizeProject, type MultiFileProject } from "../src/project/format";
import { MANIFEST_NAME, entriesToProject, parseManifest, projectToEntries } from "../src/project/serialize";
import { memoryAssetBackend, setAssetBackend, sha256Hex } from "../src/project/assets";
import { loadProject, loadWorkspace, metaOf, referencedAssetHashes, saveProject, saveProjectIndex } from "../src/project/storage";
import { saveTo, setSaveErrorHandler, versionedForSave } from "../src/project/backends/repo";
import { mergeKeepingUnknown, saveEditorSettings } from "../src/settings/storage";
import { DEFAULT_EDITOR_SETTINGS } from "../src/settings/editorSettings";
import { useApp } from "../src/state/store";
import { setProjectVersionGate } from "../src/state/store/projectsSlice";

// APP_VERSION is "2.8.0-test" (vitest.config.ts).
const NEWER = "2.9.0";
const OLDER = "2.7.3";

beforeEach(() => {
  localStorage.clear();
  setAssetBackend(memoryAssetBackend());
});

describe("version compatibility", () => {
  it("compares major.minor only", () => {
    expect(majorMinor("2.8.3-beta.1")).toBe("2.8");
    expect(projectCompat("2.8.0", "2.8.5")).toBe("same");
    expect(projectCompat("2.9.0", "2.8.5")).toBe("newer");
    expect(projectCompat("2.7.9", "2.8.0")).toBe("older");
    expect(projectCompat("2.10.0", "2.9.0")).toBe("newer");
    expect(projectCompat(undefined, "2.8.0")).toBe("same");
  });
  it("stamps the higher compatible version", () => {
    expect(stampVersion("2.8.3", "2.8.1")).toBe("2.8.3");
    expect(stampVersion("2.8.0", "2.8.1")).toBe("2.8.1");
    expect(stampVersion(undefined, "2.8.1")).toBe("2.8.1");
    expect(stampVersion("2.7.0", "2.8.1")).toBe("2.8.1");
  });
  it("finds the nearest deployed compatible version", () => {
    const index = { latest: "2.9.0", versions: [{ version: "2.9.0" }, { version: "2.8.2" }, { version: "2.8.0" }, { version: "2.7.1" }] };
    expect(nearestDeployed(index, "2.8.1")).toBe("2.8.2");
    expect(nearestDeployed(index, "2.7.0")).toBe("2.7.1");
    expect(nearestDeployed(index, "2.6.0")).toBeNull();
  });
});

describe("project format", () => {
  it("new projects carry the editor name and version", () => {
    const p = newMultiFileProject("A");
    expect(p.format).toBe(MFP_FORMAT);
    expect(p.version).toBe(APP_VERSION);
  });
  it("reads legacy projects as unversioned", () => {
    const p = normalizeProject({ format: LEGACY_MFP_FORMAT, version: "3.0.0", files: [{ id: "a", name: "main.py", content: "" }] })!;
    expect(p.format).toBe(MFP_FORMAT);
    expect(p.version).toBeUndefined();
  });
  it("keeps the version of new-format projects", () => {
    const p = normalizeProject({ format: MFP_FORMAT, version: "2.9.1", files: [] })!;
    expect(p.version).toBe("2.9.1");
  });
  it("round-trips the version through the manifest; old manifests are unversioned", async () => {
    const p = { ...newMultiFileProject("A", "python"), version: "2.9.1" };
    const { files } = projectToEntries(p);
    expect(parseManifest(files.get(MANIFEST_NAME))?.editorVersion).toBe("2.9.1");
    expect((await entriesToProject(files, "x", sha256Hex)).project.version).toBe("2.9.1");
    const m = JSON.parse(new TextDecoder().decode(files.get(MANIFEST_NAME)));
    delete m.editorVersion;
    files.set(MANIFEST_NAME, new TextEncoder().encode(JSON.stringify(m)));
    expect((await entriesToProject(files, "x", sha256Hex)).project.version).toBeUndefined();
  });
});

describe("saving", () => {
  it("stamps compatible projects, keeps older ones, refuses newer ones", () => {
    const p = newMultiFileProject("A");
    expect(versionedForSave({ ...p, version: undefined }).version).toBe(APP_VERSION);
    expect(() => versionedForSave({ ...p, version: NEWER })).toThrow(/newer/);
  });
  it("never writes a newer project to this browser", () => {
    const errors: string[] = [];
    setSaveErrorHandler((t) => errors.push(t));
    const p = { ...newMultiFileProject("Future"), version: NEWER };
    localStorage.setItem(`b2op.project.${p.id}`, JSON.stringify({ ...p, extra: "kept" }));
    expect(saveTo({ ...p, title: "Changed" }, { kind: "local" })).toBe(false);
    expect(JSON.parse(localStorage.getItem(`b2op.project.${p.id}`)!)).toMatchObject({ title: "Future", extra: "kept" });
    expect(errors).toEqual(["Changed"]);
  });
});

describe("shared browser data", () => {
  it("the project index keeps fields and entries it doesn't know", () => {
    const p = newMultiFileProject("A");
    localStorage.setItem("b2op.projects", JSON.stringify({ version: 1, activeProjectId: p.id, future: 1, projects: [{ ...metaOf(p), pinned: true }] }));
    saveProjectIndex([metaOf({ ...p, title: "B" })], p.id);
    const idx = JSON.parse(localStorage.getItem("b2op.projects")!);
    expect(idx.future).toBe(1);
    expect(idx.projects[0]).toMatchObject({ title: "B", pinned: true });
  });
  it("an index in a newer format isn't overwritten", () => {
    localStorage.setItem("b2op.projects", JSON.stringify({ version: 2, projects: [] }));
    saveProjectIndex([metaOf(newMultiFileProject("A"))], "x");
    expect(JSON.parse(localStorage.getItem("b2op.projects")!).version).toBe(2);
  });
  it("settings keep keys this version doesn't know", () => {
    expect(mergeKeepingUnknown({ a: 1, n: { x: 1, y: 2 } }, { n: { x: 5 }, b: 2 })).toEqual({ a: 1, n: { x: 5, y: 2 }, b: 2 });
    localStorage.setItem("b2op.editorSettings", JSON.stringify({ futureSetting: true }));
    saveEditorSettings(DEFAULT_EDITOR_SETTINGS);
    expect(JSON.parse(localStorage.getItem("b2op.editorSettings")!).futureSetting).toBe(true);
  });
  it("projects this version can't read stay listed; another one opens", () => {
    const future = { format: "b2op-hub-next", id: "fut", title: "Future", files: [] };
    const ok = newMultiFileProject("Readable");
    localStorage.setItem("b2op.project.fut", JSON.stringify(future));
    saveProject(ok);
    localStorage.setItem("b2op.projects", JSON.stringify({ version: 1, activeProjectId: "fut", projects: [{ id: "fut", title: "Future", updatedAt: "", fileCount: 0 }, metaOf(ok)] }));
    const w = loadWorkspace()!;
    expect(w.active.id).toBe(ok.id);
    expect(w.projects.map((m) => m.id)).toContain("fut");
    localStorage.setItem("b2op.projects", JSON.stringify({ version: 1, activeProjectId: "fut", projects: [{ id: "fut", title: "Future", updatedAt: "", fileCount: 0 }] }));
    const w2 = loadWorkspace()!;
    expect(w2.projects.map((m) => m.id)).toEqual(["fut", w2.active.id]);
    expect(localStorage.getItem("b2op.project.fut")).toBe(JSON.stringify(future));
  });

  it("image cleanup keeps every hash a stored project mentions, however it's stored", () => {
    const p = { ...newMultiFileProject("Future"), version: NEWER };
    const hash = "ab".repeat(32);
    localStorage.setItem(`b2op.project.${p.id}`, JSON.stringify({ ...p, newImageRefs: [{ blob: hash }] }));
    saveProjectIndex([metaOf(p)], p.id);
    expect(referencedAssetHashes().has(hash)).toBe(true);
  });
});

describe("opening a project from another version", () => {
  const store = (p: MultiFileProject) => {
    saveProject(p);
    useApp.setState({ projects: [...useApp.getState().projects.filter((m) => m.id !== p.id), metaOf(p)] });
  };

  it("never opens a newer project, whatever the gate says", async () => {
    setProjectVersionGate(async () => "migrate");
    const p = { ...newMultiFileProject("Future"), version: NEWER };
    localStorage.setItem(`b2op.project.${p.id}`, JSON.stringify(p));
    useApp.setState({ projects: [...useApp.getState().projects, metaOf(p)] });
    expect(await useApp.getState().switchProject(p.id)).toBe("cancelled");
    expect(useApp.getState().mfp.id).not.toBe(p.id);
    expect(JSON.parse(localStorage.getItem(`b2op.project.${p.id}`)!).version).toBe(NEWER);
  });

  it("asks about an older project: cancel leaves it as it is", async () => {
    const old: MultiFileProject = { ...newMultiFileProject("Old"), version: OLDER };
    store(old);
    let asked = 0;
    setProjectVersionGate(async () => { asked++; return "cancel"; });
    expect(await useApp.getState().switchProject(old.id)).toBe("cancelled");
    expect(asked).toBe(1);
    expect(useApp.getState().mfp.id).not.toBe(old.id);
    expect(loadProject(old.id)?.version).toBe(OLDER);
  });

  it("migrate opens it and saves it as this version", async () => {
    const old: MultiFileProject = { ...newMultiFileProject("Old"), version: OLDER };
    store(old);
    setProjectVersionGate(async () => "migrate");
    expect(await useApp.getState().switchProject(old.id)).toBe(true);
    expect(useApp.getState().mfp.id).toBe(old.id);
    expect(loadProject(old.id)?.version).toBe(APP_VERSION);
  });

  it("a newer patch of the same minor is kept when saving", async () => {
    const p: MultiFileProject = { ...newMultiFileProject("Patch"), version: "2.8.4" };
    store(p);
    expect(await useApp.getState().switchProject(p.id)).toBe(true);
    useApp.getState().persist();
    expect(loadProject(p.id)?.version).toBe("2.8.4");
  });

  it("an older project is copied without being migrated in place", async () => {
    const old: MultiFileProject = { ...newMultiFileProject("Old"), version: OLDER };
    store(old);
    await useApp.getState().duplicateProject(old.id);
    expect(loadProject(old.id)?.version).toBe(OLDER);
    const copy = useApp.getState().projects.find((m) => m.title === "Old copy");
    expect(copy && loadProject(copy.id)?.version).toBe(APP_VERSION);
  });

  it("a compatible project opens without asking", async () => {
    let asked = 0;
    setProjectVersionGate(async () => { asked++; return "cancel"; });
    const legacy = { ...newMultiFileProject("Legacy"), version: undefined };
    store(legacy);
    expect(await useApp.getState().switchProject(legacy.id)).toBe(true);
    expect(asked).toBe(0);
  });

  it("imports of newer projects are refused", async () => {
    const p = { ...newMultiFileProject("Future"), version: NEWER };
    await expect(useApp.getState().importProject(p, false)).rejects.toThrow(/newer/);
  });
});
