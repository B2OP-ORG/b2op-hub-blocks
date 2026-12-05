// Shapes of the translation catalogs. English (locales/en) is the source of
// truth; every other language is checked against it at compile time.

import type { en } from "./locales/en";

/** CLDR plural categories; i18next picks `<key>_<category>` via Intl.PluralRules. */
export type PluralCategory = "zero" | "one" | "two" | "few" | "many" | "other";

/** English catalog with its literal strings widened to `string`. */
export type Messages = Widen<typeof en>;

type Widen<T> = { [K in keyof T]: T[K] extends string ? string : Widen<T[K]> };

/**
 * What another language provides: any subset of the English keys (missing
 * ones fall back to English). Where English has a plural pair `x_one` /
 * `x_other`, a language may use whichever plural forms it needs (`x_few`, …).
 * Unknown keys are compile errors (typos, keys removed from English).
 */
export type Translation<T = Messages> =
  { [K in keyof T]?: T[K] extends string ? string : Translation<T[K]> } &
  { [K in keyof T as K extends `${infer B}_other` ? `${B}_${PluralCategory}` : never]?: string };

/**
 * Key of an English message that needs no values ("settings.title", …): what
 * constants store to translate later with `t(key)`. Messages with `{{…}}`
 * placeholders or plural forms are called with their literal key instead.
 */
export type MessageKey = PlainKeys<typeof en>;

type PlainKeys<T, P extends string = ""> = {
  [K in keyof T & string]: T[K] extends string
    ? T[K] extends `${string}{{${string}` ? never : `${P}${K}`
    : PlainKeys<T[K], `${P}${K}.`>;
}[keyof T & string];

/** One top-level part of a translation (e.g. `Section<"settings">`), for per-file catalogs. */
export type Section<K extends keyof Messages> = NonNullable<Translation[K]>;
