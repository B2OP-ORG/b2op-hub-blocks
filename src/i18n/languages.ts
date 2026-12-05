// The languages the editor can show. To add one, see docs/I18N.md.

import type { Translation } from "./types";

export interface LanguageInfo {
  /** BCP 47 tag: "en", "hu", "pt-BR", … (also the folder name under locales/ and docs/guides/). */
  code: string;
  /** The language's own name, shown in Settings → General → Language. */
  name: string;
  /** UI strings. English is bundled; other languages load on demand. */
  messages: () => Promise<Translation>;
  /** Blockly's translation of its built-in blocks and menus (node_modules/blockly/msg/<code>.mjs). */
  blockly: () => Promise<Record<string, string>>;
}

type Module<T> = Promise<Record<string, unknown> & T>;
const blocklyMsgs = (m: Module<object>) => m as unknown as Promise<Record<string, string>>;

export const LANGUAGES: LanguageInfo[] = [
  {
    code: "en",
    name: "English",
    messages: () => import("./locales/en").then((m) => m.en),
    blockly: () => blocklyMsgs(import("blockly/msg/en")),
  },
  // {
  //   code: "hu",
  //   name: "Magyar",
  //   messages: () => import("./locales/hu").then((m) => m.hu),
  //   blockly: () => blocklyMsgs(import("blockly/msg/hu")),
  // },
];

export const DEFAULT_LANGUAGE = "en";

/** Settings value meaning "follow the browser's language". */
export const AUTO_LANGUAGE = "auto";

export const languageInfo = (code: string) => LANGUAGES.find((l) => l.code === code);

/**
 * The language to show: the explicit setting if it is available, otherwise
 * the first of the browser's preferred languages we have (exact tag first,
 * then its base language, e.g. "pt-PT" → "pt"), otherwise English.
 */
export function resolveLanguage(setting: string, preferred: readonly string[], available: readonly string[] = LANGUAGES.map((l) => l.code)): string {
  const lower = available.map((c) => c.toLowerCase());
  const find = (tag: string) => {
    const t = tag.toLowerCase();
    let i = lower.indexOf(t);
    if (i < 0) i = lower.indexOf(t.split("-")[0]);
    if (i < 0) i = lower.findIndex((c) => c.split("-")[0] === t.split("-")[0]);
    return i >= 0 ? available[i] : null;
  };
  if (setting && setting !== AUTO_LANGUAGE) {
    const exact = lower.indexOf(setting.toLowerCase());
    if (exact >= 0) return available[exact];
  }
  for (const tag of preferred) {
    const hit = find(tag);
    if (hit) return hit;
  }
  return available.includes(DEFAULT_LANGUAGE) ? DEFAULT_LANGUAGE : available[0];
}
