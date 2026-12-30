// Documentation for the desktop app: the structure of the Docs tab, and golden files of what
// this app makes from the stubs and guides, which desktop/src/docs/ must reproduce.

import { promises as fs } from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

import { blockExporters } from "./desktop-blocks.mjs";

const GUIDES = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../src/docs/guides");

/** Pages for context help: of each block type (null: that of its category), category and place. */
async function helpTable(load) {
  const { CATEGORY_HELP, PLACE_HELP, blockHelp } = await load("/src/docs/blockHelp.ts");
  const { types } = await blockExporters.find((e) => e.file === "blocks/defs.json").data(load);
  const blocks = Object.keys(types).sort().map((type) => [type, blockHelp(type)]);
  return { blocks: Object.fromEntries(blocks.filter(([, page]) => page)), categories: CATEGORY_HELP, places: PLACE_HELP };
}

/** Order and groups of the guides, the packages and titles of the reference, context help. */
export const docsExporters = [
  {
    file: "docs.json",
    data: async (load) => {
      const { GUIDE_ORDER } = await load("/src/docs/guides/index.ts");
      const { ROOTS, TITLES } = await load("/src/docs/apiModel.ts");
      return { guides: GUIDE_ORDER, roots: ROOTS, titles: TITLES, help: await helpTable(load) };
    },
  },
];

/** Docstrings with everything the stubs do not (yet) use. */
const RST_SAMPLES = [
  "Use ``x = 1`` and :func:`~hub.lcd.on` or :class:`Other`, :meth:`the function <hub.exit>`.",
  "``:func:`not.a.role` `` and `text <https://example.com/a>`_ or `other <x>`__.",
  "Example::\n\n    a = 1\n        b = 2\n\nDone.",
  "::\n\n    a = 1\n",
  ".. code-block:: python\n   :linenos:\n\n   hub.lcd.on()\n\nAfter.",
  ".. code::\n\n   x\n",
  ".. note:: Short.\n   Longer :mod:`hub`.\n\nText",
  ".. seealso::\n   There.\n",
  "Args:\n    speed (int): how fast,\n        -100..100\n    *args: more\n    just text\nReturns:\n    int: a number\n    Nothing.",
  "Example:\n    >>> hub.exit()\n    ... more\n",
  "Examples:\n    Only words here.\n",
  "Raises:\n",
  "* one\n* two\n    indented\n\n\n\n\nlast",
];

export const docsGoldenExporters = [
  {
    file: "docs.json",
    data: async (load) => {
      const { apiModules, resolveQualified, searchIndex } = await load("/src/docs/apiModel.ts");
      const { expandGuide, pageContent } = await load("/src/docs/pages.ts");
      const { onlyFor } = await load("/src/docs/only.ts");
      const { rstToMarkdown } = await load("/src/docs/rst.ts");
      const { GUIDE_ORDER } = await load("/src/docs/guides/index.ts");
      const mods = apiModules();
      const guides = {};
      for (const lang of (await fs.readdir(GUIDES, { withFileTypes: true })).filter((e) => e.isDirectory()).map((e) => e.name).sort()) {
        guides[lang] = {};
        for (const id of GUIDE_ORDER.flatMap((g) => g.ids)) {
          const text = await fs.readFile(path.join(GUIDES, lang, `${id}.md`), "utf8").catch(() => null);
          if (text !== null) guides[lang][id] = expandGuide(onlyFor(text, "desktop"));
        }
      }
      return {
        modules: Object.fromEntries([...mods].map(([name, m]) => [name, m]).sort(([a], [b]) => (a < b ? -1 : 1))),
        pages: Object.fromEntries([...mods.keys()].sort().map((name) => [name, pageContent(`api:${name}`).markdown])),
        guides,
        search: searchIndex(mods).sort((a, b) => (a.id < b.id ? -1 : 1)),
        rst: RST_SAMPLES.map((source) => ({
          source,
          markdown: rstToMarkdown(source, (name) => {
            const t = resolveQualified(name.replace(/^~/, ""));
            return t && `doc:${t.module}/${t.member}`;
          }),
        })),
      };
    },
  },
];
