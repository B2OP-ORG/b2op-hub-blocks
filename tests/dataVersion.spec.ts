import { beforeEach, describe, expect, it, vi } from "vitest";
import { checkDataVersion, DATA_VERSION_KEY } from "../src/project/dataVersion";
import { memoryAssetBackend, readOnlyOverlay } from "../src/project/assets";
import { newMultiFileProject } from "../src/project/format";

beforeEach(() => localStorage.clear());

describe("checkDataVersion", () => {
  it("claims fresh or older data for this build", () => {
    expect(checkDataVersion("2.7.0", false)).toBeNull();
    expect(localStorage.getItem(DATA_VERSION_KEY)).toBe("2.7.0");
    localStorage.setItem(DATA_VERSION_KEY, "2.6.0");
    expect(checkDataVersion("2.7.0", false)).toBeNull();
    expect(localStorage.getItem(DATA_VERSION_KEY)).toBe("2.7.0");
  });
  it("reports data from a newer version and leaves the marker", () => {
    localStorage.setItem(DATA_VERSION_KEY, "2.8.0");
    expect(checkDataVersion("2.7.0", false)).toBe("2.8.0");
    expect(localStorage.getItem(DATA_VERSION_KEY)).toBe("2.8.0");
  });
  it("a guest session doesn't raise the marker", () => {
    localStorage.setItem(DATA_VERSION_KEY, "2.6.0");
    expect(checkDataVersion("2.7.0", true)).toBeNull();
    expect(localStorage.getItem(DATA_VERSION_KEY)).toBe("2.6.0");
  });
});

describe("readOnlyOverlay", () => {
  it("reads through, keeps writes and deletes in memory", async () => {
    const base = memoryAssetBackend();
    await base.put("a", new Uint8Array([1]));
    const ro = readOnlyOverlay(base);
    expect(await ro.get("a")).toEqual(new Uint8Array([1]));
    await ro.put("b", new Uint8Array([2]));
    expect(await ro.get("b")).toEqual(new Uint8Array([2]));
    expect(await base.get("b")).toBeUndefined();
    expect(await ro.keys()).toEqual(["b"]);
    await ro.delete("a");
    expect(await base.get("a")).toEqual(new Uint8Array([1]));
  });
});

describe("project storage when read-only", () => {
  it("keeps saves in memory and leaves localStorage alone", async () => {
    vi.resetModules();
    vi.doMock("../src/project/dataVersion", () => ({ storageReadOnly: () => true, newerDataVersion: "9.9.9" }));
    const storage = await import("../src/project/storage");
    const p = newMultiFileProject("Mine");
    const key = `b2op.project.${p.id}`;
    localStorage.setItem(key, JSON.stringify({ ...p, title: "Stored" }));

    expect(storage.loadProject(p.id)?.title).toBe("Stored");
    expect(storage.saveProject({ ...p, title: "Edited" })).toBe(true);
    expect(storage.loadProject(p.id)?.title).toBe("Edited");
    expect(JSON.parse(localStorage.getItem(key)!).title).toBe("Stored");

    storage.removeProject(p.id);
    expect(storage.loadProject(p.id)).toBeNull();
    expect(localStorage.getItem(key)).not.toBeNull();

    storage.saveProjectIndex([storage.metaOf(p)], p.id);
    expect(localStorage.getItem("b2op.projects")).toBeNull();
    vi.doUnmock("../src/project/dataVersion");
  });
});
