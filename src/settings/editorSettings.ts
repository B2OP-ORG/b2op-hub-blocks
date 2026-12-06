/** Global editor settings (persisted in localStorage, not part of a project). */

import { DEFAULT_PANEL_LAYOUT, normalizePanelLayout } from "./panelLayout";

export type LspMode = "off" | "worker" | "remote";

// ── Editor settings (global, persisted in localStorage) ──────────────────────

export type SidebarTabId = "explorer" | "projects" | "devices" | "inspector" | "docs" | "examples";
export const SIDEBAR_TAB_IDS: SidebarTabId[] = ["explorer", "projects", "devices", "inspector", "docs", "examples"];

/** Tab ids of older versions → their replacement (the SD card and Device tabs became the Inspector). */
const LEGACY_TAB_IDS: Record<string, SidebarTabId> = { sdcard: "inspector", device: "inspector" };

/** A stored tab id in today's terms (null: unknown). */
export function migrateTabId(id: unknown): SidebarTabId | null {
  if (typeof id !== "string") return null;
  if ((SIDEBAR_TAB_IDS as string[]).includes(id)) return id as SidebarTabId;
  return LEGACY_TAB_IDS[id] ?? null;
}

/**
 * Stored tab order / hidden tabs in today's terms: legacy ids mapped (first
 * one wins), unknown ones dropped, new ones inserted (the Devices tab before
 * the Inspector, others at the end).
 */
export function migrateSidebarTabs(order: unknown[], hidden: unknown[]): { tabOrder: SidebarTabId[]; hiddenTabs: SidebarTabId[] } {
  const tabOrder: SidebarTabId[] = [];
  for (const t of order) {
    const id = migrateTabId(t);
    if (id && !tabOrder.includes(id)) tabOrder.push(id);
  }
  for (const t of SIDEBAR_TAB_IDS) {
    if (tabOrder.includes(t)) continue;
    const at = t === "devices" ? tabOrder.indexOf("inspector") : -1;
    if (at >= 0) tabOrder.splice(at, 0, t);
    else tabOrder.push(t);
  }
  // A legacy tab counts as hidden only when every tab it maps from was hidden.
  const hiddenSet = new Set(hidden.filter((t): t is string => typeof t === "string"));
  const hiddenTabs = SIDEBAR_TAB_IDS.filter((t) => {
    if (hiddenSet.has(t)) return true;
    const sources = Object.keys(LEGACY_TAB_IDS).filter((k) => LEGACY_TAB_IDS[k] === t);
    const present = sources.filter((k) => order.includes(k));
    return present.length > 0 && present.every((k) => hiddenSet.has(k));
  });
  return { tabOrder, hiddenTabs };
}

export interface SidebarSettings {
  side: "left" | "right";
  /** Display order of the activity-bar icons. */
  tabOrder: SidebarTabId[];
  hiddenTabs: SidebarTabId[];
}

export interface MonacoSettings {
  fontSize: number;
  /** Empty string = Monaco's default monospace stack. */
  fontFamily: string;
  fontLigatures: boolean;
  /** 0 = automatic (derived from font size). */
  lineHeight: number;
  tabSize: number;
  insertSpaces: boolean;
  detectIndentation: boolean;
  wordWrap: "off" | "on" | "wordWrapColumn" | "bounded";
  wordWrapColumn: number;
  lineNumbers: "on" | "off" | "relative";
  minimap: boolean;
  minimapSide: "right" | "left";
  renderWhitespace: "none" | "boundary" | "selection" | "trailing" | "all";
  renderLineHighlight: "none" | "gutter" | "line" | "all";
  cursorStyle: "line" | "block" | "underline" | "line-thin" | "block-outline" | "underline-thin";
  cursorBlinking: "blink" | "smooth" | "phase" | "expand" | "solid";
  cursorSmoothCaretAnimation: "off" | "explicit" | "on";
  smoothScrolling: boolean;
  scrollBeyondLastLine: boolean;
  mouseWheelZoom: boolean;
  bracketPairColorization: boolean;
  bracketPairGuides: boolean;
  indentationGuides: boolean;
  autoClosingBrackets: "always" | "languageDefined" | "beforeWhitespace" | "never";
  autoClosingQuotes: "always" | "languageDefined" | "beforeWhitespace" | "never";
  folding: boolean;
  stickyScroll: boolean;
  quickSuggestions: boolean;
  suggestPreview: boolean;
  acceptSuggestionOnEnter: "on" | "smart" | "off";
  parameterHints: boolean;
}

export const DEFAULT_MONACO_SETTINGS: MonacoSettings = {
  fontSize: 13,
  fontFamily: "",
  fontLigatures: false,
  lineHeight: 0,
  tabSize: 4,
  insertSpaces: true,
  detectIndentation: true,
  wordWrap: "off",
  wordWrapColumn: 80,
  lineNumbers: "on",
  minimap: false,
  minimapSide: "right",
  renderWhitespace: "selection",
  renderLineHighlight: "line",
  cursorStyle: "line",
  cursorBlinking: "blink",
  cursorSmoothCaretAnimation: "off",
  smoothScrolling: false,
  scrollBeyondLastLine: false,
  mouseWheelZoom: false,
  bracketPairColorization: true,
  bracketPairGuides: false,
  indentationGuides: true,
  autoClosingBrackets: "languageDefined",
  autoClosingQuotes: "languageDefined",
  folding: true,
  stickyScroll: false,
  quickSuggestions: true,
  suggestPreview: true,
  acceptSuggestionOnEnter: "on",
  parameterHints: true,
};

export const DEFAULT_SIDEBAR_SETTINGS: SidebarSettings = {
  side: "left",
  tabOrder: [...SIDEBAR_TAB_IDS],
  hiddenTabs: [],
};

/** When a running program is reloaded after its files change. */
export type AutoReloadMode = "off" | "delay" | "focus";

export interface AutoReloadRule {
  /** off = never; delay = `delaySec` after the last change; focus = when leaving the editor. */
  mode: AutoReloadMode;
  delaySec: number;
}

/** Auto-reload per kind of file: blocks files, scene files, other Python files. */
export interface AutoReloadSettings {
  blocks: AutoReloadRule;
  scenes: AutoReloadRule;
  python: AutoReloadRule;
}

export const DEFAULT_AUTO_RELOAD: AutoReloadSettings = {
  blocks: { mode: "off", delaySec: 1 },
  scenes: { mode: "off", delaySec: 1 },
  python: { mode: "off", delaySec: 2 },
};

/**
 * Scene / remote editors: rotating a widget by its corner handle snaps to
 * `near` degree steps while the pointer is within `distance` screen px of the
 * widget, and to the finer `far` steps further out.
 */
export interface RotateSnapSettings {
  near: number;
  far: number;
  distance: number;
}

export const DEFAULT_ROTATE_SNAP: RotateSnapSettings = { near: 15, far: 1, distance: 80 };

export interface EditorSettings {
  /** UI language tag ("en", …), or "auto" = the browser's language. Applied on page load. */
  language: string;
  darkMode: boolean;
  showAdvanced: boolean;
  allowRoot: boolean;
  lspMode: LspMode;
  lspRemoteUrl: string;
  toolboxBlockScale: number;
  /** USB connections: ask the hub to echo all BLE traffic to the console (debug). */
  bleEchoOverUsb: boolean;
  /**
   * Reconnect, without a chooser, hubs whose link dropped and the project's
   * hubs when the browser already permits them (run/autoConnect.ts).
   */
  autoReconnect: boolean;
  sidebar: SidebarSettings;
  monaco: MonacoSettings;
  /** Reload the running program when its files change. */
  autoReload: AutoReloadSettings;
  /** Scene / remote editors: tool panels around the canvas (see panelLayout.ts). */
  panelLayout: string;
  /** Scene / remote editors: snapping of the rotate handle. */
  rotateSnap: RotateSnapSettings;
}

export const DEFAULT_EDITOR_SETTINGS: EditorSettings = {
  language: "auto",
  darkMode: true,
  showAdvanced: true,
  allowRoot: false,
  lspMode: "worker",
  lspRemoteUrl: "ws://localhost:3001",
  toolboxBlockScale: 0.75,
  bleEchoOverUsb: false,
  autoReconnect: true,
  sidebar: DEFAULT_SIDEBAR_SETTINGS,
  monaco: DEFAULT_MONACO_SETTINGS,
  autoReload: DEFAULT_AUTO_RELOAD,
  panelLayout: DEFAULT_PANEL_LAYOUT,
  rotateSnap: DEFAULT_ROTATE_SNAP,
};

/** Merge stored (possibly partial / older) settings over the defaults. */
export function mergeEditorSettings(raw: unknown): EditorSettings {
  const r = (raw && typeof raw === "object" ? raw : {}) as Partial<EditorSettings>;
  const sidebar = { ...DEFAULT_SIDEBAR_SETTINGS, ...(r.sidebar ?? {}) };
  Object.assign(sidebar, migrateSidebarTabs(
    Array.isArray(sidebar.tabOrder) ? sidebar.tabOrder : [],
    Array.isArray(sidebar.hiddenTabs) ? sidebar.hiddenTabs : [],
  ));
  return {
    ...DEFAULT_EDITOR_SETTINGS,
    ...r,
    sidebar,
    monaco: { ...DEFAULT_MONACO_SETTINGS, ...(r.monaco ?? {}) },
    autoReload: {
      blocks: { ...DEFAULT_AUTO_RELOAD.blocks, ...(r.autoReload?.blocks ?? {}) },
      scenes: { ...DEFAULT_AUTO_RELOAD.scenes, ...(r.autoReload?.scenes ?? {}) },
      python: { ...DEFAULT_AUTO_RELOAD.python, ...(r.autoReload?.python ?? {}) },
    },
    panelLayout: normalizePanelLayout(r.panelLayout ?? DEFAULT_PANEL_LAYOUT),
    rotateSnap: { ...DEFAULT_ROTATE_SNAP, ...(r.rotateSnap ?? {}) },
    language: typeof r.language === "string" && r.language ? r.language : DEFAULT_EDITOR_SETTINGS.language,
  };
}
