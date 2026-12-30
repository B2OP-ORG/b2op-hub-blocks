// @vitest-environment node
import { describe, it, expect } from "vitest";
import { execFileSync } from "node:child_process";
import { mkdirSync, mkdtempSync, readdirSync, readFileSync, realpathSync, rmSync, symlinkSync, existsSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import path from "node:path";

// The Python in the guides: every sample and every name in the text goes through pyright with the
// stubs of the firmware, so a function that was renamed there can't stay in a guide.
// The firmware repo checks its own docs the same way (tools/check_docs.py).

const ROOT = path.resolve(__dirname, "..");
const GUIDES = path.join(ROOT, "src/docs/guides");
const STUBS = path.join(ROOT, "src/lsp/stubs/files");

interface Sample { file: string; line: number; setup: string; code: string }

/** The Python blocks of a guide; `line` is that of the first line of the code, from 1. */
function samples(file: string): Sample[] {
  const text = readFileSync(path.join(GUIDES, file), "utf8");
  return [...text.matchAll(/(?:^::: setup\n([\s\S]*?)^:::\n)?^```python\n([\s\S]*?)^```$/gm)].map((m) => ({
    file,
    line: text.slice(0, m.index + m[0].indexOf("```python\n")).split("\n").length + 1,
    setup: m[1] ?? "",
    code: m[2],
  }));
}

/** What a page may take for granted, as in desktop/src/docs/Snippets.cpp. */
const IMPORTS = "import hub, lpf2, machine, remote, time\n";

/** An import or "name = ..." that is complete on its line: later samples of the page know it. */
const isCarried = (line: string) =>
  /^(import|from) /.test(line) || (/^[A-Za-z_]\w* *= *[^=]/.test(line) && !/[([{,\\]\s*(#.*)?$/.test(line));

const guides = (lang: string) => readdirSync(path.join(GUIDES, lang)).filter((f) => f.endsWith(".md")).sort();
const languages = readdirSync(GUIDES).filter((d) => !d.includes(".") && existsSync(path.join(GUIDES, d, "motors.md")));

/** `place` says where a line of the program (from 0) comes from; null: checked with an earlier sample. */
interface Program { source: string; place: (line: number) => string | null }

function programs(): Program[] {
  const out: Program[] = [];
  for (const lang of languages) {
    for (const name of guides(lang)) {
      const file = `${lang}/${name}`;
      const carried: string[] = [];
      for (const s of samples(file)) {
        const own = `${IMPORTS}${s.setup}`.split("\n").length - 1;
        const before = own + carried.length;
        out.push({
          source: [IMPORTS, s.setup, ...carried.map((l) => `${l}\n`), s.code].join(""),
          place: (line) => (line >= own && line < before ? null : `${file}:${Math.max(line - before, 0) + s.line}`),
        });
        carried.push(...s.code.split("\n").filter(isCarried));
      }
      // Names in the text, such as `hub.led.setColor(255, 0, 0)`
      const names: { text: string; line: number }[] = [];
      readFileSync(path.join(GUIDES, file), "utf8").replace(/^```[\s\S]*?^```$/gm, (code) => code.replace(/[^\n]/g, "")).split("\n")
        .forEach((text, i) => {
          for (const m of text.matchAll(/`((?:hub|lpf2|machine|remote)(?:\.[A-Za-z_]\w*)+)/g)) names.push({ text: m[1], line: i + 1 });
        });
      if (names.length) out.push({ source: IMPORTS + names.map((n) => `${n.text}\n`).join(""), place: (line) => `${file}:${names[line - 1].line}` });
    }
  }
  return out;
}

function pyright(all: Program[]): string[] {
  const dir = realpathSync(mkdtempSync(path.join(tmpdir(), "b2op-guides-")));
  try {
    // One folder of stubs, in which ours replace those of the stock MicroPython
    const stubs = path.join(dir, "typings");
    mkdirSync(stubs);
    for (const from of [STUBS, path.join(STUBS, "typings")]) {
      for (const name of readdirSync(from)) {
        if (name !== "typings" && !existsSync(path.join(stubs, name))) symlinkSync(path.join(from, name), path.join(stubs, name));
      }
    }
    all.forEach((p, i) => writeFileSync(path.join(dir, `sample_${i}.py`), p.source));
    writeFileSync(path.join(dir, "menu.py"), "from typing import Any\ndef __getattr__(name: str) -> Any: ...\n"); // the scene of the guide
    writeFileSync(path.join(dir, "pyrightconfig.json"), JSON.stringify({
      include: ["*.py"], stubPath: stubs, typeshedPath: path.join(STUBS, "typings"), pythonVersion: "3.10",
      // "setup" says what is plugged in, device() can't know it
      reportAssignmentType: "none",
      // A sample doesn't ask at every step whether something is plugged in
      reportOptionalMemberAccess: "none", reportOptionalSubscript: "none", reportOptionalIterable: "none", reportOptionalOperand: "none",
      reportRedeclaration: "none", reportUnusedExpression: "none", reportMissingModuleSource: "none",
    }));
    let out: string;
    try {
      out = execFileSync(process.execPath, [path.join(ROOT, "node_modules/pyright/index.js"), "-p", dir, "--outputjson"], { encoding: "utf8", maxBuffer: 1 << 26 });
    } catch (e) {
      out = (e as { stdout: string }).stdout; // exit code 1: there are errors
    }
    const result = JSON.parse(out) as {
      generalDiagnostics: { file: string; severity: string; message: string; range?: { start: { line: number } } }[];
      summary: { filesAnalyzed: number };
    };
    expect(result.summary.filesAnalyzed).toBeGreaterThanOrEqual(all.length);
    return result.generalDiagnostics.flatMap((d) => {
      const n = /sample_(\d+)\.py$/.exec(d.file)?.[1];
      const place = d.severity === "error" && n ? all[+n].place(d.range?.start.line ?? 0) : null;
      return place ? [`${place}: ${d.message}`] : [];
    });
  } finally {
    rmSync(dir, { recursive: true, force: true });
  }
}

/** Python without comments and with empty strings: what has to be the same in every language. */
const untranslated = (code: string) =>
  code.replace(/("""|''')[\s\S]*?\1|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|[ \t]*#[^\n]*/g, (m) => (/^\s*#/.test(m) ? "" : '""'));

describe("Python in the guides", () => {
  it("fits the API of the firmware, in every language", () => {
    const all = programs();
    expect(all.length).toBeGreaterThan(100);
    expect(pyright(all)).toEqual([]);
  }, 120_000);

  it("reports a wrong name", () => {
    const place = (line: number) => `line ${line}`;
    const wrong = pyright([{ source: "import hub\nhub.led.setColour(1)\n", place }, { source: "import hub\nhub.led.setColor(1)\n", place }]);
    expect(wrong).toHaveLength(2);
    expect(wrong[0]).toMatch(/^line 1: .*setColour/);
  }, 120_000);

  it("is the same in every language, apart from comments and texts in quotes", () => {
    expect(languages).toEqual(["en", "hu"]);
    for (const lang of languages) {
      expect(guides(lang)).toEqual(guides("en"));
      for (const name of guides(lang)) {
        const of = (l: string) => samples(`${l}/${name}`).map((s) => untranslated(s.setup + s.code));
        expect(of(lang), `${lang}/${name}`).toEqual(of("en"));
      }
    }
  });
});
