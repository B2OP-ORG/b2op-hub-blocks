// UI translations (i18next). English is loaded synchronously when this module
// is first imported, so `t()` works everywhere (tests included); `initI18n()`
// switches to the user's language once, before the app renders. Changing the
// language reloads the page.
//
// main.tsx imports the app only after initI18n(), so app code may translate
// anywhere. Rules (see docs/I18N.md):
//  - Prefer translating when rendering / when a dialog opens; keep message
//    keys (`MessageKey`) in constants.
//  - `import { t } from "../i18n"` works in components and plain code alike
//    (the language never changes while the page is open).
//  - Rich text: <Trans i18nKey="…" />; the catalog may use <b>, <i>, <code>,
//    <kbd>, <br/> directly, other tags need `components`.

import i18n from "i18next";
import { initReactI18next } from "react-i18next";
import * as BlocklyEn from "blockly/msg/en";
import { en } from "./locales/en";
import { AUTO_LANGUAGE, DEFAULT_LANGUAGE, languageInfo, resolveLanguage } from "./languages";
import { loadGuideTranslations } from "../docs/guides";

export { AUTO_LANGUAGE, LANGUAGES, languageInfo, resolveLanguage } from "./languages";
export type { MessageKey, Messages, Translation } from "./types";

void i18n.use(initReactI18next).init({
  resources: { [DEFAULT_LANGUAGE]: { translation: en } },
  lng: DEFAULT_LANGUAGE,
  fallbackLng: DEFAULT_LANGUAGE,
  initAsync: false,
  returnNull: false,
  // React escapes text itself.
  interpolation: { escapeValue: false },
  // Dev builds: report keys missing from the English catalog (they render as the key).
  saveMissing: import.meta.env.DEV,
  missingKeyHandler: (_lngs, _ns, key) => console.warn(`[i18n] missing message key "${key}"`),
  react: {
    useSuspense: false,
    transSupportBasicHtmlNodes: true,
    transKeepBasicHtmlNodesFor: ["br", "b", "strong", "i", "em", "code", "kbd"],
  },
});

/** Translate outside React components. Same signature as i18next's `t`. */
export const t = i18n.t.bind(i18n);

/**
 * Message for a key built at run time (e.g. `blocks.${type}.message`), or
 * undefined when the catalog has none. Prefer `t()` with literal keys, which
 * the compiler checks.
 */
export function messageFor(key: string, values?: Record<string, unknown>): string | undefined {
  return i18n.exists(key) ? (i18n.t as unknown as (k: string, v?: Record<string, unknown>) => string)(key, values) : undefined;
}

let blocklyMessages: Record<string, string> = BlocklyEn as unknown as Record<string, string>;

/** Blockly's own messages (built-in blocks, context menus) for the active language. */
export const getBlocklyMessages = () => blocklyMessages;

/** The active language tag ("en", "hu", …), for Intl formatting and <html lang>. */
export const currentLanguage = () => i18n.language;

/**
 * Switch to the language chosen in the settings (`"auto"`: the browser's).
 * Call once before rendering. A language that fails to load leaves English.
 */
export async function initI18n(setting: string = AUTO_LANGUAGE, preferred: readonly string[] = navigator.languages ?? [navigator.language]): Promise<string> {
  const code = resolveLanguage(setting, preferred);
  const info = languageInfo(code);
  if (info && code !== DEFAULT_LANGUAGE) {
    try {
      const [messages, blockly] = await Promise.all([info.messages(), info.blockly(), loadGuideTranslations(code)]);
      i18n.addResourceBundle(code, "translation", messages, true, true);
      blocklyMessages = { ...blocklyMessages, ...blockly };
      await i18n.changeLanguage(code);
    } catch (e) {
      console.warn(`[i18n] could not load language "${code}", using English`, e);
    }
  }
  if (typeof document !== "undefined") {
    document.documentElement.lang = i18n.language;
    document.documentElement.dir = i18n.dir();
  }
  return i18n.language;
}

export default i18n;
