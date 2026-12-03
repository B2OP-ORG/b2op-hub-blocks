import { describe, expect, it } from "vitest";
import boardVersions from "../src/device/boardVersions.json";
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

describe("boardVersions JSON", () => {
  it("has B2OP Hub board entry", () => {
    expect((boardVersions as Record<string, unknown>)["B2OP Hub"]).toBeDefined();
  });

  it("each entry has latestFwVersion and manifestFile", () => {
    type Entry = { latestFwVersion: string; manifestFile: string };
    const board = (boardVersions as Record<string, Record<string, Entry>>)["B2OP Hub"];
    for (const entry of Object.values(board)) {
      expect(entry).toHaveProperty("latestFwVersion");
      expect(entry).toHaveProperty("manifestFile");
      expect(typeof entry.latestFwVersion).toBe("string");
      expect(typeof entry.manifestFile).toBe("string");
    }
  });

  it("latestFwVersion values are valid semver strings", () => {
    type Entry = { latestFwVersion: string };
    const board = (boardVersions as Record<string, Record<string, Entry>>)["B2OP Hub"];
    for (const entry of Object.values(board)) {
      const [major, minor, patch] = parseSemver(entry.latestFwVersion);
      expect(major + minor + patch).toBeGreaterThanOrEqual(0);
    }
  });
});

describe("hosted firmware catalog", () => {
  it("lists every board revision, generic boards included", async () => {
    const { FIRMWARE_CATALOG, firmwareBoards, firmwareFor, firmwareRevisions } = await import("../src/device/firmwareCatalog");
    expect(firmwareBoards()).toEqual(expect.arrayContaining(["B2OP Hub", "Generic ESP32-S3", "Generic ESP32-S3 N32R8V"]));
    expect(firmwareFor("Generic ESP32-S3", "v1.0.0")?.manifestFile).toBe("/firmware/generic_esp32s3/v1.0.0/manifest.json");
    expect(firmwareRevisions("B2OP Hub").map((e) => e.revision)).toContain("v1.1.0");
    expect(firmwareFor("Nope", "v1")).toBeUndefined();
    expect(FIRMWARE_CATALOG.length).toBeGreaterThanOrEqual(3);
  });

  it("every manifest exists and its parts are in public/", async () => {
    const { FIRMWARE_CATALOG } = await import("../src/device/firmwareCatalog");
    const { existsSync, readFileSync } = await import("node:fs");
    const { dirname, join } = await import("node:path");
    for (const e of FIRMWARE_CATALOG) {
      const file = join("public", e.manifestFile);
      expect(existsSync(file), file).toBe(true);
      const m = JSON.parse(readFileSync(file, "utf8")) as { name: string; builds: { chipFamily: string; parts: { path: string; offset: number }[] }[] };
      expect(m.name).toBe(e.board);
      for (const part of m.builds.flatMap((b) => b.parts)) expect(existsSync(join(dirname(file), part.path)), part.path).toBe(true);
    }
  });
});
