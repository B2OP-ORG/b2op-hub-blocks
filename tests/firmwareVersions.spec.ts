import { afterEach, describe, expect, it, vi } from "vitest";
import { parseSemver, isNewer, isDevBuild } from "../src/device/fwVersion";

describe("parseSemver", () => {
  it("strips leading v", () => expect(parseSemver("v1.2.3")).toEqual([1, 2, 3]));
  it("works without leading v", () => expect(parseSemver("1.2.3")).toEqual([1, 2, 3]));
  it("defaults missing parts to 0", () => expect(parseSemver("v2")).toEqual([2, 0, 0]));
});

describe("isNewer", () => {
  it("returns true when major is higher",  () => expect(isNewer("v2.0.0", "v1.0.0")).toBe(true));
  it("returns true when minor is higher",  () => expect(isNewer("v1.1.0", "v1.0.0")).toBe(true));
  it("returns true when patch is higher",  () => expect(isNewer("v1.0.1", "v1.0.0")).toBe(true));
  it("returns false when equal",           () => expect(isNewer("v1.0.0", "v1.0.0")).toBe(false));
  it("returns false when latest is older", () => expect(isNewer("v1.0.0", "v1.1.0")).toBe(false));
  it("respects major over minor",          () => expect(isNewer("v1.9.0", "v2.0.0")).toBe(false));
});

describe("isDevBuild", () => {
  it("treats dirty suffix as dev",      () => expect(isDevBuild("v1.1.0-dirty")).toBe(true));
  it("treats git hash suffix as dev",   () => expect(isDevBuild("v1.1.0+abc1234")).toBe(true));
  it("treats clean release as prod",    () => expect(isDevBuild("v1.1.0")).toBe(false));
  it("treats empty string as prod",     () => expect(isDevBuild("")).toBe(false));
});

const BASE = "https://fw.b2op.com/bin";
/** A catalog as tools/fw_deploy.sh publishes it. */
const CATALOG = {
  "B2OP Hub": {
    "v1.1.0": {
      folder: "b2op_hub_v1.1.0",
      latestFwVersion: "v2.7.0",
      manifestFile: `${BASE}/b2op_hub_v1.1.0/v2.7.0/manifest.json`,
      versions: { "v2.6.0": `${BASE}/b2op_hub_v1.1.0/v2.6.0/manifest.json`, "v2.7.0": `${BASE}/b2op_hub_v1.1.0/v2.7.0/manifest.json` },
      description: "The B2OP Hub (hardware revision v1.1.0).",
      prepare: "Turn off the hub.",
      category: "B2OP",
    },
    "v1.0.2": { latestFwVersion: "v2.7.0", manifestFile: `${BASE}/b2op_hub_v1.0.2/v2.7.0/manifest.json`, category: "B2OP" },
  },
  "Generic ESP32-S3": {
    "v1.0.0": {
      latestFwVersion: "v2.7.0",
      manifestFile: `${BASE}/generic_esp32s3/v2.7.0/manifest.json`,
      category: "Generic modules",
      aliases: ["esp32-s3-wroom-1"],
    },
  },
  Broken: { "v1": { description: "no version / manifest" } },
};

describe("firmware catalog", () => {
  afterEach(() => vi.unstubAllGlobals());

  it("lists every board revision of the loaded catalog, skipping incomplete entries", async () => {
    const { setFirmwareCatalog, firmwareCatalog, firmwareBoards, firmwareFor, firmwareRevisions } = await import("../src/device/firmwareCatalog");
    setFirmwareCatalog(CATALOG);
    expect(firmwareBoards()).toEqual(["B2OP Hub", "Generic ESP32-S3"]);
    expect(firmwareFor("B2OP Hub", "v1.1.0")?.prepare).toBe("Turn off the hub.");
    expect(firmwareFor("Generic ESP32-S3", "v1.0.0")?.manifestFile).toBe(`${BASE}/generic_esp32s3/v2.7.0/manifest.json`);
    expect(firmwareRevisions("B2OP Hub").map((e) => e.revision)).toEqual(["v1.1.0", "v1.0.2"]);
    expect(firmwareFor("Broken", "v1")).toBeUndefined();
    expect(firmwareCatalog()).toHaveLength(3);
  });

  it("groups boards by category and searches aliases", async () => {
    const { setFirmwareCatalog, firmwareBoardGroups } = await import("../src/device/firmwareCatalog");
    setFirmwareCatalog(CATALOG);
    expect(firmwareBoardGroups().map((g) => g.category)).toEqual(["B2OP", "Generic modules"]);
    expect(firmwareBoardGroups("wroom").flatMap((g) => g.boards.map((b) => b.board))).toEqual(["Generic ESP32-S3"]);
  });

  it("fetches the catalog from the firmware server once", async () => {
    vi.resetModules();
    const fetchMock = vi.fn(async () => new Response(JSON.stringify(CATALOG), { status: 200 }));
    vi.stubGlobal("fetch", fetchMock);
    const cat = await import("../src/device/firmwareCatalog");
    await cat.loadFirmwareCatalog();
    await cat.loadFirmwareCatalog();
    expect(fetchMock).toHaveBeenCalledTimes(1);
    expect(fetchMock.mock.calls[0]).toEqual([cat.FW_CATALOG_URL, { cache: "no-cache" }]);
    expect(cat.firmwareBoards()).toContain("B2OP Hub");
  });

  it("rejects when the server can't be reached, and retries on the next call", async () => {
    vi.resetModules();
    const fetchMock = vi.fn(async () => new Response("", { status: 404 }));
    vi.stubGlobal("fetch", fetchMock);
    const cat = await import("../src/device/firmwareCatalog");
    await expect(cat.loadFirmwareCatalog()).rejects.toThrow("HTTP 404");
    expect(cat.firmwareCatalog()).toEqual([]);
    fetchMock.mockImplementation(async () => new Response(JSON.stringify(CATALOG), { status: 200 }));
    await cat.loadFirmwareCatalog();
    expect(fetchMock).toHaveBeenCalledTimes(2);
    expect(cat.firmwareCatalog()).toHaveLength(3);
  });
});
