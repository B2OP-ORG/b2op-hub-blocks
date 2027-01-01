// Friendly guide pages: Markdown files in <lang>/<id>.md (English in en/,
// bundled; other languages load with the UI language, and a guide that is not
// translated yet shows in English). The order and grouping here is the order
// shown in the Docs tab.
//
// Special syntax (handled by DocPage):
//   [text](doc:guide:<id>)          link to another guide
//   [text](doc:api:hub.lcd#on)      link to a reference entry
//   ::: api hub.lcd.backlight       embed that function's reference card
//                                   (docstring comes from the stubs, so the
//                                   text stays in sync with editor hovers)
//   ![what it shows](picture:blocks/motor-run)
//                                   a generated picture (see ../pictures/),
//                                   in a paragraph of its own
//   ::: only web … :::              text for this app only, or for the desktop
//                                   app with `only desktop` (see ../only.ts)
//   ::: setup … :::                 before a Python code block: what it leaves
//                                   out, for the desktop app's language server;
//                                   never shown

import { onlyFor } from "../only";

const english = import.meta.glob("./en/*.md", { query: "?raw", import: "default", eager: true }) as Record<string, string>;
const others = import.meta.glob(["./*/*.md", "!./en/*.md"], { query: "?raw", import: "default" }) as Record<string, () => Promise<string>>;

/** Translation key (under `docs.guideGroups`) of a group of guides. */
export type GuideGroup = "startHere" | "hub" | "lego";

export interface Guide {
  id: string;
  title: string;
  group: GuideGroup;
  markdown: string;
  /** Language of `markdown` ("en" when the guide isn't translated). */
  lang: string;
}

/** Also exported for the desktop app (scripts/desktop-docs.mjs). */
export const GUIDE_ORDER: { group: GuideGroup; ids: string[] }[] = [
  { group: "startHere", ids: ["getting-started", "program-lifecycle", "live-mode", "examples"] },
  { group: "hub", ids: ["ports", "light", "buttons", "motion-sensor", "screen", "scenes", "sound", "battery", "i2c", "board", "messages", "app-controls"] },
  { group: "lego", ids: ["lego-devices", "motors", "sensors", "colors-and-constants", "simple-hub", "remote-control", "power-functions", "port-expander", "virtual-ports", "pretend-to-be-a-hub"] },
];

function titleOf(md: string, id: string): string {
  return /^#\s+(.+)$/m.exec(md)?.[1].trim() ?? id;
}

/** Guide id → translated Markdown, for the active language. */
let translated: Record<string, string> = {};
let translatedLang = "en";
let cache: Guide[] | null = null;

/** Load the guides translated to `lang` (called by initI18n). */
export async function loadGuideTranslations(lang: string): Promise<void> {
  const prefix = `./${lang}/`;
  const entries = await Promise.all(
    Object.entries(others)
      .filter(([path]) => path.startsWith(prefix))
      .map(async ([path, load]) => [path.slice(prefix.length, -3), await load()] as const),
  );
  translated = Object.fromEntries(entries);
  translatedLang = lang;
  cache = null;
}

/** All guides in Docs-tab order, in the active language where translated. */
export function guides(): Guide[] {
  cache ??= GUIDE_ORDER.flatMap(({ group, ids }) =>
    ids.flatMap((id) => {
      const own = translated[id];
      const source = own ?? english[`./en/${id}.md`];
      if (typeof source !== "string") return [];
      const md = onlyFor(source, "web");
      return [{ id, group, title: titleOf(md, id), markdown: md, lang: own ? translatedLang : "en" }];
    }),
  );
  return cache;
}

export const guideById = (id: string) => guides().find((g) => g.id === id);
