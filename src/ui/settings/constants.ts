import type { AutoReloadMode, AutoReloadSettings } from "../../settings/editorSettings";

import type { MessageKey } from "../../i18n";

export type Section = "general" | "sidebar" | "visual" | "blocks" | "code" | "lsp" | "device" | "run";

export const SECTIONS: Section[] = ["general", "sidebar", "visual", "blocks", "code", "lsp", "device", "run"];

export const RELOAD_MODES: { value: AutoReloadMode; label: MessageKey }[] = [
  { value: "off", label: "common.off" },
  { value: "delay", label: "settings.run.modeDelay" },
  { value: "focus", label: "settings.run.modeFocus" },
];

export const RELOAD_KINDS: { kind: keyof AutoReloadSettings; label: MessageKey; help: MessageKey }[] = [
  { kind: "blocks", label: "settings.run.blocksFiles", help: "settings.run.blocksFilesHelp" },
  { kind: "scenes", label: "settings.run.sceneFiles", help: "settings.run.sceneFilesHelp" },
  { kind: "python", label: "settings.run.pythonFiles", help: "settings.run.pythonFilesHelp" },
];

/** Font stacks offered in the code editor settings; "" = Monaco's default (label translated). Font names stay as they are. */
export const FONT_PRESETS: { label: string; value: string }[] = [
  { label: "", value: "" },
  { label: "JetBrains Mono", value: "'JetBrains Mono', monospace" }, // i18n-ignore
  { label: "Fira Code", value: "'Fira Code', monospace" }, // i18n-ignore
  { label: "Cascadia Code", value: "'Cascadia Code', monospace" }, // i18n-ignore
  { label: "Source Code Pro", value: "'Source Code Pro', monospace" }, // i18n-ignore
  { label: "Consolas", value: "Consolas, monospace" }, // i18n-ignore
  { label: "Menlo", value: "Menlo, monospace" }, // i18n-ignore
  { label: "Courier New", value: "'Courier New', monospace" }, // i18n-ignore
];

/** localStorage flag: "true" = don't prompt for firmware updates. */
export const FW_KEY = "b2op.suppressFwUpdates";

/** Firmware update prompts on connect are on (Settings → General). */
export function fwPromptsEnabled(): boolean {
  try { return localStorage.getItem(FW_KEY) !== "true"; } catch { return true; }
}

export function setFwPromptsEnabled(on: boolean): void {
  try { if (on) localStorage.removeItem(FW_KEY); else localStorage.setItem(FW_KEY, "true"); } catch { /* ignore */ }
}
