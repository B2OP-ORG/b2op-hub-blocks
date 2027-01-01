import { describe, expect, it } from "vitest";
import { parseStub, logicalLines, cleanDoc } from "../src/docs/stubParser";
import { apiModules, publicMembers, resolveName, resolveQualified, searchIndex, summary } from "../src/docs/apiModel";
import { rstToMarkdown } from "../src/docs/rst";
import { findPicture } from "../src/docs/pictures";

const SRC = `"""Module doc.

More text.
"""
from typing import overload
from lpf2.devices import hub_led as _hub_led
from . import lcd as lcd

led: _hub_led
"""The LED."""
RED: int = 9
"""Red."""

def plain(a: int, b: str = "x") -> None:
    """Do a thing.

    Args:
        a: first
    """
    ...

def oneline(x) -> int: ...

def multi(
    a: int,
    b: int,
) -> int:
    """Multi-line signature."""
    ...

class thing(base):
    """A thing."""

    speed: int
    """Speed."""

    def __init__(self, port: int) -> None: ...

    @staticmethod
    def make(n: int) -> "thing":
        """Factory."""
        ...

    @overload
    def go(self) -> None:
        """Go."""
        ...
    @overload
    def go(self, speed: int) -> None: ...

    def _hidden(self) -> None: ...
`;

describe("stubParser", () => {
  const m = parseStub(SRC, "hub", true);

  it("reads module docstring and imports", () => {
    expect(m.doc).toBe("Module doc.\n\nMore text.");
    expect(m.imports._hub_led).toBe("lpf2.devices.hub_led");
    expect(m.imports.lcd).toBe("hub.lcd");
  });

  it("reads attributes with docs", () => {
    expect(m.members.find((x) => x.name === "led")).toMatchObject({ kind: "attribute", type: "_hub_led", doc: "The LED." });
    expect(m.members.find((x) => x.name === "RED")).toMatchObject({ type: "int", value: "9", doc: "Red." });
  });

  it("reads functions incl. multi-line signatures", () => {
    expect(m.members.find((x) => x.name === "plain")).toMatchObject({ signature: '(a: int, b: str = "x") -> None', doc: "Do a thing.\n\nArgs:\n    a: first" });
    expect(m.members.find((x) => x.name === "oneline")).toMatchObject({ signature: "(x) -> int", doc: "" });
    expect(m.members.find((x) => x.name === "multi")).toMatchObject({ signature: "(a: int, b: int,) -> int", doc: "Multi-line signature." });
  });

  it("reads classes, strips self, merges overloads", () => {
    const cls = m.members.find((x) => x.name === "thing");
    expect(cls?.kind).toBe("class");
    if (cls?.kind !== "class") return;
    expect(cls.bases).toEqual(["base"]);
    expect(cls.doc).toBe("A thing.");
    const names = cls.members.map((x) => x.name);
    expect(names).toEqual(["speed", "__init__", "make", "go", "_hidden"]);
    expect(cls.members.find((x) => x.name === "__init__")).toMatchObject({ signature: "(port: int) -> None" });
    expect(cls.members.find((x) => x.name === "make")).toMatchObject({ signature: "(n: int) -> \"thing\"", decorators: ["staticmethod"] });
    expect(cls.members.find((x) => x.name === "go")).toMatchObject({ signature: "() -> None", overloads: ["(speed: int) -> None"], doc: "Go." });
  });

  it("ignores comments and joins brackets", () => {
    const ll = logicalLines("x: int  # comment\ny = (1,\n  2)\n");
    expect(ll.map((l) => l.text)).toEqual(["x: int", "y = (1, 2)"]);
  });

  it("cleanDoc dedents", () => {
    expect(cleanDoc("First.\n\n    Second\n      third\n")).toBe("First.\n\nSecond\n  third");
  });
});

describe("apiModel (real stubs)", () => {
  const mods = apiModules();

  it("includes hub and lpf2 packages only", () => {
    expect(mods.has("hub")).toBe(true);
    expect(mods.has("hub.lcd")).toBe(true);
    expect(mods.has("lpf2.devices")).toBe(true);
    expect(mods.has("lvgl")).toBe(false);
    expect(mods.get("hub")!.children).toContain("hub.lcd");
  });

  it("resolves aliases, locals and qualified names", () => {
    expect(resolveName("_hub_led", "hub")).toEqual({ module: "lpf2.devices", member: "hub_led" });
    expect(resolveName("sd_remount", "hub")).toEqual({ module: "hub", member: "sd_remount" });
    expect(resolveQualified("hub.lcd.on")).toEqual({ module: "hub.lcd", member: "on" });
    expect(resolveQualified("nope.nothing")).toBeNull();
  });

  it("builds a search index", () => {
    const hits = searchIndex();
    expect(hits.some((h) => h.label === "hub.lcd.on()")).toBe(true);
  });

  it("shows the classes that a program only gets objects of", () => {
    const hits = searchIndex().map((h) => h.label);
    for (const name of ["lpf2.button", "lpf2.remote_buttons", "lpf2.motor_settings", "hub.imu.vec3"]) expect(hits).toContain(name);
    expect(hits).toContain("lpf2.button.onPressed()");
    expect(hits.some((h) => /[._]_/.test(h))).toBe(false);
    expect(pageContent("api:lpf2#_button.onPressed")!.markdown).toContain('<a id="api-_button-onPressed"></a>');
    for (const name of apiModules().keys()) {
      // Without the anchors and links; __init__ and __version__ are real names
      const shown = pageContent(`api:${name}`)!.markdown.replace(/<a id="[^"]*">|\(doc:[^)]*\)/g, "");
      expect(shown.match(/(?<![\w*])_[a-z]\w*/g) ?? [], name).toEqual([]);
    }
  });

  it("summarises first sentence", () => {
    expect(summary("Turn it on. Then more.\n\nDetails.")).toBe("Turn it on.");
  });
});

describe("rstToMarkdown", () => {
  const resolve = (n: string) => (n.includes("known") ? `doc:api:${n.replace(/^~/, "")}` : null);

  it("converts literals and roles", () => {
    expect(rstToMarkdown("Use ``x = 1`` and :func:`~mod.known` or :class:`Other`.", resolve))
      .toBe("Use `x = 1` and [`known`](doc:api:mod.known) or `Other`.");
  });

  it("converts code-block directives and literal blocks", () => {
    expect(rstToMarkdown("Example::\n\n    a = 1\n    b = 2\n\nDone.")).toBe("Example:\n\n```python\na = 1\nb = 2\n```\n\nDone.");
    expect(rstToMarkdown(".. code-block:: python\n\n   hub.lcd.on()\n")).toBe("```python\nhub.lcd.on()\n```");
  });

  it("converts Google-style sections", () => {
    expect(rstToMarkdown("Args:\n    speed (int): how fast,\n        -100..100\n    port: which port\nReturns:\n    Nothing."))
      .toBe("**Args:**\n\n- **speed** (int): how fast, -100..100\n- **port**: which port\n\n**Returns:**\n\n- Nothing.");
  });
});

import { guides } from "../src/docs/guides";
import { pageContent } from "../src/docs/pages";
import { onlyFor, onlyProblems } from "../src/docs/only";
import { apiModules as allModules } from "../src/docs/apiModel";
import { exampleTitle, groupExamples, exampleDescription, pathInExample } from "../src/examples/model";

// Every language, as text files: also the desktop app reads them.
const guideFiles = import.meta.glob("../src/docs/guides/*/*.md", { query: "?raw", import: "default", eager: true }) as Record<string, string>;

describe("sections for one app", () => {
  const md = "# T\n\nBoth.\n\n::: only desktop\nD\n\n::: api hub.exit\n:::\n::: only web\nW\n:::\nEnd.";

  it("keeps those of the app and drops the others", () => {
    expect(onlyFor(md, "web")).toBe("# T\n\nBoth.\n\nW\nEnd.");
    expect(onlyFor(md, "desktop")).toBe("# T\n\nBoth.\n\nD\n\n::: api hub.exit\nEnd.");
    expect(onlyFor("no sections\n:::", "web")).toBe("no sections\n:::");
    const code = "A\n\n::: setup\nx: int\n:::\n```python\nx\n```";
    expect(onlyFor(code, "web")).toBe("A\n\n```python\nx\n```");
    expect(onlyFor(code, "desktop")).toBe("A\n\n<!-- setup\nx: int\n-->\n```python\nx\n```");
    expect(onlyProblems(code)).toEqual([]);
    expect(onlyProblems("::: setup\nx\n:::\ntext")).toEqual(["line 3: a setup without Python code behind it"]);
  });

  it("finds mistakes", () => {
    expect(onlyProblems(md)).toEqual([]);
    expect(onlyProblems("::: only web\nx")).toEqual(["line 1: the section is not closed"]);
    expect(onlyProblems("::: only phone\n:::")).toEqual(['line 1: unknown app "phone"']);
    expect(onlyProblems(":::")).toEqual(['line 1: ":::" without a section']);
    expect(onlyProblems("::: only web\n::: only desktop\n:::")).toEqual(["line 2: a section inside the one of line 1"]);
    expect(onlyProblems("::: note")).toEqual(['line 1: unknown marker "::: note"']);
  });

  it("are written correctly in every guide of every language", () => {
    expect(Object.keys(guideFiles).length).toBeGreaterThanOrEqual(48);
    for (const [path, text] of Object.entries(guideFiles)) expect(onlyProblems(text), path).toEqual([]);
  });
});

describe("pictures of the guides", () => {
  // Every file, those of the desktop app too.
  const files = new Set(Object.keys(import.meta.glob("../src/docs/pictures/{blocks,screens,app}/*.png", { query: "?url", import: "default" })).map((f) => f.replace("../src/docs/pictures/", "")));
  const uses = Object.entries(guideFiles).flatMap(([path, text]) =>
    [...text.matchAll(/!\[([^\]]*)\]\(([^)]*)\)/g)].map((m) => ({ path, lang: /\/(\w+)\/[^/]+$/.exec(path)![1], alt: m[1], address: m[2] })));
  const names = [...new Set(uses.map((u) => u.address.replace("picture:", "")))];
  const languages = ["en", "hu"];
  const variants = (name: string) =>
    name.startsWith("screens/") ? [`${name}.png`]
    : name.startsWith("blocks/") ? languages.map((l) => `${name}.${l}.png`)
    : languages.flatMap((l) => ["web", "desktop"].flatMap((app) => ["light", "dark"].map((look) => `${name}.${app}.${l}.${look}.png`)));

  it("are named and described, each in a paragraph of its own", () => {
    expect(uses.length).toBeGreaterThan(30);
    for (const u of uses) {
      expect(u.address, u.path).toMatch(/^picture:(blocks|screens|app)\/[a-z0-9-]+$/);
      expect(u.alt.length, `${u.path}: ${u.address}`).toBeGreaterThan(10);
      expect(guideFiles[u.path]).toContain(`\n\n![${u.alt}](${u.address})\n\n`.trimEnd());
    }
  });

  it("are the same ones in every language", () => {
    const of = (lang: string) => uses.filter((u) => u.lang === lang).map((u) => `${u.path.replace(/.*\//, "")} ${u.address}`);
    expect(of("hu")).toEqual(of("en"));
  });

  it("exist for both apps, languages and themes, and no other files do (npm run guide-pictures)", () => {
    expect([...files].sort()).toEqual(names.flatMap(variants).sort());
  });

  it("are found by the web app", () => {
    for (const name of names) for (const lang of languages) for (const dark of [false, true]) {
      const url = findPicture(name, lang, dark)?.url;
      expect(url, name).toContain(`${name}.`);
      if (name.startsWith("app/")) expect(url).toContain(`.web.${lang}.${dark ? "dark" : "light"}.png`);
      if (name.startsWith("blocks/")) expect(url).toContain(`.${lang}.png`);
    }
    expect(findPicture("blocks/motor-run", "xx", false)?.url).toContain("motor-run.en.png");
    expect(findPicture("blocks/nothing", "en", false)).toBeNull();
    expect(findPicture("../guides/en", "en", false)).toBeNull();
  });
});

describe("guides", () => {
  it("has all listed guides", () => {
    expect(guides().length).toBeGreaterThanOrEqual(20);
  });

  it("every ::: api embed and doc: link resolves", () => {
    const broken: string[] = [];
    for (const g of guides()) {
      for (const m of g.markdown.matchAll(/^:::\s*api\s+([\w.]+)\s*$/gm)) {
        if (!resolveQualified(m[1])?.member) broken.push(`${g.id}: ::: api ${m[1]}`);
      }
      for (const m of g.markdown.matchAll(/\(doc:([^)]+)\)/g)) {
        if (!pageContent(m[1])) broken.push(`${g.id}: doc:${m[1]}`);
      }
      expect(pageContent(`guide:${g.id}`)!.markdown).not.toContain("Unknown reference");
    }
    expect(broken).toEqual([]);
  });

  it("every API module page renders", () => {
    for (const name of allModules().keys()) {
      const page = pageContent(`api:${name}`);
      expect(page?.markdown.length).toBeGreaterThan(10);
    }
  });
});

describe("examples model", () => {
  it("makes friendly titles", () => {
    expect(exampleTitle("grove_i2c_mpu6050.py")).toBe("Grove i2c mpu6050");
    expect(exampleTitle("dumbCar.py")).toBe("Dumb car");
    expect(exampleTitle("project_demo")).toBe("Project demo");
  });

  it("groups files and folders", () => {
    const g = groupExamples(["b.py", "project_demo/main.py", "project_demo/ticker.py", "a.py"]);
    expect(g.map((e) => e.id)).toEqual(["a.py", "b.py", "project_demo"]);
    expect(g[2]).toMatchObject({ folder: true, files: ["project_demo/main.py", "project_demo/ticker.py"] });
    expect(pathInExample(g[2], "project_demo/ticker.py")).toBe("ticker.py");
    expect(pathInExample(g[0], "a.py")).toBe("a.py");
  });

  it("reads descriptions from docstrings or comments", () => {
    expect(exampleDescription('"""Remote hub scanner: mirror status."""\nimport x')).toBe("Remote hub scanner: mirror status.");
    expect(exampleDescription('"""Project demo — a folder.\n\nMore."""')).toBe("Project demo — a folder.");
    expect(exampleDescription("# Blink the LED\nimport hub")).toBe("Blink the LED");
    expect(exampleDescription("import hub")).toBe("");
  });
});

describe("remote module reference", () => {
  it("is a root with its functions and constants", () => {
    const mod = apiModules().get("remote");
    expect(mod?.title).toBe("Remote controls");
    const names = publicMembers(mod!.members).map((m) => m.name);
    for (const n of ["get", "age_ms", "items", "create_message", "send", "INT", "FLOAT", "BOOL", "STR"]) expect(names).toContain(n);
    expect(names).not.toContain("__getattr__");
    expect(resolveQualified("remote.send")).toEqual({ module: "remote", member: "send" });
  });
});

import { CATEGORY_HELP, GENERAL_CATEGORIES, PLACE_HELP, blockHelp } from "../src/docs/blockHelp";
import toolbox from "../desktop/data/generated/blocks/toolbox.json";

describe("context help", () => {
  /** A page id whose page and anchor exist. */
  const exists = (id: string) => {
    const [page, anchor] = id.split("#");
    if (page.startsWith("api:")) return !!resolveQualified(`${page.slice(4)}.${anchor}`)?.member;
    const name = page.slice("guide:".length);
    const files = Object.entries(guideFiles).filter(([path]) => path.endsWith(`/${name}.md`));
    return files.length >= 2 && files.every(([, text]) => !anchor || text.includes(`<a id="${anchor}"></a>`));
  };

  it("has a page for every toolbox category, and no others", () => {
    expect(Object.keys(CATEGORY_HELP).sort()).toEqual(toolbox.categories.flatMap((c) => (c.id ? [c.id] : [])).sort());
    for (const id of [...Object.values(CATEGORY_HELP), ...Object.values(PLACE_HELP)]) expect(exists(id), id).toBe(true);
  });

  it("has a page for every block of the toolbox, except general ones", () => {
    for (const category of toolbox.categories.filter((c) => c.id)) {
      if (GENERAL_CATEGORIES.includes(category.id!)) continue;
      for (const item of (Array.isArray(category.contents) ? category.contents : []) as { type?: string }[]) {
        if (!item.type) continue;
        const page = blockHelp(item.type);
        expect(page, item.type).not.toBeNull();
        expect(exists(page!), `${item.type}: ${page}`).toBe(true);
      }
    }
  });
});

describe("guide wording", () => {
  it("fits both apps: what only one has is in a section of its own", () => {
    for (const [path, text] of Object.entries(guideFiles)) {
      if (path.endsWith("/live-mode.md")) continue; // tells how the two differ
      expect(onlyFor(text, "desktop"), path).not.toMatch(/browser|böngész|sidebar|oldalsáv|(Examples|Devices|Docs)\W* tab|(Példák|Eszközök|Súgó)\W* fül|▾|Letölt|ownload/);
    }
  });
});
