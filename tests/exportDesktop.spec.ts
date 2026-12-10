// @vitest-environment node
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { promises as fs } from "node:fs";
import os from "node:os";
import path from "node:path";
import pkg from "../package.json";
// @ts-expect-error plain JS build script without types
import { buildFiles, findDifferences, writeFiles } from "../scripts/export-desktop.mjs";

describe("export-desktop", () => {
  let dir: string;
  beforeEach(async () => { dir = await fs.mkdtemp(path.join(os.tmpdir(), "export-desktop-")); });
  afterEach(() => fs.rm(dir, { recursive: true }));

  it("loads web modules and gives the same result twice", async () => {
    const first: Map<string, string> = await buildFiles();
    expect(JSON.parse(first.get("version.json")!)).toEqual({ version: pkg.version });
    expect([...(await buildFiles())]).toEqual([...first]);
  });

  it("has been run after the last change of its sources", async () => {
    expect(await findDifferences(await buildFiles())).toEqual([]);
  });

  it("reports changed, missing and left-over files, and repairs them", async () => {
    const files = new Map([["a.json", "1\n"], ["sub/b.json", "2\n"]]);
    expect(await findDifferences(files, dir)).toEqual(["missing: a.json", "missing: sub/b.json"]);
    await writeFiles(files, dir);
    expect(await findDifferences(files, dir)).toEqual([]);

    await fs.writeFile(path.join(dir, "a.json"), "changed\n");
    await fs.rm(path.join(dir, "sub/b.json"));
    await fs.writeFile(path.join(dir, "old.json"), "3\n");
    expect(await findDifferences(files, dir)).toEqual([
      "out of date: a.json", "missing: sub/b.json", "not exported any more: old.json",
    ]);
    await writeFiles(files, dir);
    expect(await findDifferences(files, dir)).toEqual([]);
  });
});
