// Compare a translation with the English catalog (used by tests/i18n.spec.ts).

import type { PluralCategory } from "./types";

type Tree = { [k: string]: string | Tree };

const PLURAL = /_(zero|one|two|few|many|other)$/;

/** Flatten a catalog to "a.b.c" → string. */
export function flatten(tree: Tree, prefix = "", out: Record<string, string> = {}): Record<string, string> {
  for (const [k, v] of Object.entries(tree)) {
    if (typeof v === "string") out[prefix + k] = v;
    else flatten(v, `${prefix}${k}.`, out);
  }
  return out;
}

/** `{{value}}` names, and Blockly's `%1`, `%2`, … slots in block messages. */
const placeholders = (s: string) => [
  ...[...s.matchAll(/\{\{\s*([\w.]+)[^}]*\}\}/g)].map((m) => m[1]),
  ...[...s.matchAll(/%(\d+)/g)].map((m) => `%${m[1]}`),
].sort();
const tags = (s: string) => [...s.matchAll(/<\/?([a-zA-Z][\w-]*)\s*\/?>/g)].map((m) => m[0].replace(/\s+/g, "")).sort();
const same = (a: string[], b: string[]) => a.length === b.length && a.every((x, i) => x === b[i]);

export interface TranslationReport {
  /** English keys the translation lacks (shown in English). */
  missing: string[];
  /** Keys English doesn't have (typos, removed messages). */
  unknown: string[];
  /** Messages whose {{placeholders}} or <tags> differ from English. */
  mismatched: { key: string; problem: string }[];
}

export function checkTranslation(english: Tree, translation: Tree): TranslationReport {
  const en = flatten(english);
  const tr = flatten(translation);
  const report: TranslationReport = { missing: [], unknown: [], mismatched: [] };
  /** English message a translated key corresponds to (plural forms → English `_other`). */
  const source = (key: string): string | undefined => {
    if (key in en) return en[key];
    const base = key.replace(PLURAL, "");
    return base !== key ? en[`${base}_other`] : undefined;
  };
  for (const key of Object.keys(en)) {
    const base = key.replace(PLURAL, "");
    const plural = base !== key;
    // A plural message counts as present when the translation has any form of it.
    const present = plural ? Object.keys(tr).some((k) => k.replace(PLURAL, "") === base && PLURAL.test(k)) : key in tr;
    if (!present && !(plural && report.missing.includes(base))) report.missing.push(plural ? base : key);
  }
  for (const [key, text] of Object.entries(tr)) {
    const src = source(key);
    if (src === undefined) { report.unknown.push(key); continue; }
    const plural = PLURAL.test(key);
    // Plural forms may leave out {{count}} ("one" is often written as a word).
    const want = placeholders(src).filter((p) => !(plural && p === "count"));
    const got = placeholders(text).filter((p) => !(plural && p === "count"));
    if (!same(want, got)) report.mismatched.push({ key, problem: `placeholders ${got.join(" ") || "(none)"} ≠ English ${want.join(" ") || "(none)"}` });
    else if (!same(tags(src), tags(text))) report.mismatched.push({ key, problem: `tags ${tags(text).join(" ")} ≠ English ${tags(src).join(" ")}` });
  }
  return report;
}

export type { PluralCategory };
