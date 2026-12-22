// @vitest-environment node
import { afterEach, beforeEach, describe, expect, it } from "vitest";
import { promises as fs } from "node:fs";
import os from "node:os";
import path from "node:path";
import pkg from "../package.json";
// @ts-expect-error plain JS build script without types
import { GOLDEN_DEST, buildFiles, checkMessages, exportPalette, findDifferences, goldenExporters, writeFiles } from "../scripts/export-desktop.mjs";

describe("export-desktop", () => {
  let dir: string;
  beforeEach(async () => { dir = await fs.mkdtemp(path.join(os.tmpdir(), "export-desktop-")); });
  afterEach(() => fs.rm(dir, { recursive: true }));

  it("loads web modules and gives the same result twice", async () => {
    const first: Map<string, string> = await buildFiles();
    expect(JSON.parse(first.get("version.json")!)).toEqual({ version: pkg.version });
    expect([...(await buildFiles())]).toEqual([...first]);
  }, 120_000); // the block data runs headless Blockly in two languages, the generator data once more

  it("has been run after the last change of its sources", async () => {
    expect(await findDifferences(await buildFiles())).toEqual([]);
    // The code generator's golden files run the codegen tests in a vitest of their own and
    // translate hundreds of programs: `npm run export-desktop -- --check` compares those.
    type Exporter = { file: string };
    const quick = (goldenExporters as Exporter[]).filter((e) => !e.file.startsWith("codegen/"));
    const differences: string[] = await findDifferences(await buildFiles(quick), GOLDEN_DEST);
    expect(differences.filter((d) => !d.includes("codegen/"))).toEqual([]);
  }, 60_000);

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

  it("exports colours with their transparency", () => {
    expect(exportPalette({ dark: true, text: "#DFF5fb", overlay: "rgba(0,0,0,0.6)", shadow: "0 10px 30px rgba(0, 111, 143, 0.25)" }))
      .toEqual({ text: "#dff5fbff", overlay: "#00000099", shadow: "#006f8f40" });
    expect(() => exportPalette({ text: "red" })).toThrow("text: red");
  });

  it("accepts only message features that the desktop app has", () => {
    const ok = { a: "{{count}} of {{total}}", "b.c_one": "x", "b.c_other": "y", tags: "<b>x</b><br/><code>&lt;</code>", plain: "import <name>" };
    expect(checkMessages("en", ok)).toBe(ok);
    for (const [key, text, problem] of [
      ["a_few", "x", "few"], ["a_one", "x", "without"], ["a", "$t(b)", "nesting"], ["a", "{{count, number}}", "{{count, number}}"],
      ["a", "{{- html}}", "{{- html}}"], ["a", "<link>x</link>", "</link>"],
    ]) expect(() => checkMessages("en", { [key]: text }), `${key}: ${text}`).toThrow(problem);
  });
});
