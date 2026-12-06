import { DEFAULT_EDITOR_SETTINGS, mergeEditorSettings, type EditorSettings } from "./editorSettings";

// Per-browser UI state and global settings (localStorage).

const KEY_EDITOR_SETTINGS = "b2op.editorSettings";
const KEY_SIDEBAR = "b2op.sidebar";

// Legacy project keys, read only to migrate old editor settings.
const KEY_AUTOSAVE = "b2op.autosave";
const KEY_TABS = "b2op.tabs";

// ── Sidebar layout (per-browser UI state, not a setting) ─────────────────────

export interface SidebarLayout {
  activeTab: string;
  collapsed: boolean;
  width: number;
}

export const DEFAULT_SIDEBAR_WIDTH = 240;

export function loadSidebarLayout(): SidebarLayout {
  const def: SidebarLayout = { activeTab: "explorer", collapsed: false, width: DEFAULT_SIDEBAR_WIDTH };
  try {
    const raw = localStorage.getItem(KEY_SIDEBAR);
    if (!raw) return def;
    const p = JSON.parse(raw) as Partial<SidebarLayout>;
    return {
      activeTab: typeof p.activeTab === "string" ? p.activeTab : def.activeTab,
      collapsed: typeof p.collapsed === "boolean" ? p.collapsed : def.collapsed,
      width: typeof p.width === "number" && Number.isFinite(p.width) ? p.width : def.width,
    };
  } catch {
    return def;
  }
}

export function saveSidebarLayout(l: SidebarLayout): void {
  try { localStorage.setItem(KEY_SIDEBAR, JSON.stringify(l)); } catch { /* ignore */ }
}

// ── Python preview panel (per-browser UI state, per editor type) ─────────────

export interface PythonPreviewLayout {
  open: boolean;
  /** Width when open (kept while closed). */
  width: number;
}

/** Editors with a Python preview panel; each keeps its own panel state. */
export type PythonPanelKind = "blocks" | "scene";
export type PythonPreviewLayouts = Record<PythonPanelKind, PythonPreviewLayout>;

const KEY_PY_PREVIEW = "b2op.pythonPreview";
/** Older drawer size: a number, 0 = closed. */
const KEY_PY_PREVIEW_OLD = "drawer.python";
export const DEFAULT_PY_PREVIEW_WIDTH = 360;

function parseLayout(p: unknown, def: PythonPreviewLayout): PythonPreviewLayout {
  if (!p || typeof p !== "object") return def;
  const l = p as Partial<PythonPreviewLayout>;
  return {
    open: typeof l.open === "boolean" ? l.open : def.open,
    width: typeof l.width === "number" && Number.isFinite(l.width) && l.width > 0 ? l.width : def.width,
  };
}

export function loadPythonPreview(): PythonPreviewLayouts {
  const def: PythonPreviewLayout = { open: false, width: DEFAULT_PY_PREVIEW_WIDTH };
  const both = (l: PythonPreviewLayout): PythonPreviewLayouts => ({ blocks: { ...l }, scene: { ...l } });
  try {
    const raw = localStorage.getItem(KEY_PY_PREVIEW);
    if (raw) {
      const p = JSON.parse(raw) as Record<string, unknown>;
      // Older format: one layout shared by all editors.
      if (p && ("open" in p || "width" in p)) return both(parseLayout(p, def));
      return { blocks: parseLayout(p?.blocks, def), scene: parseLayout(p?.scene, def) };
    }
    const old = Number(localStorage.getItem(KEY_PY_PREVIEW_OLD));
    if (Number.isFinite(old) && old > 0) return both({ open: true, width: old });
  } catch { /* corrupt / unavailable storage */ }
  return both(def);
}

export function savePythonPreview(l: PythonPreviewLayouts): void {
  try { localStorage.setItem(KEY_PY_PREVIEW, JSON.stringify(l)); } catch { /* ignore */ }
}

// ── Editor settings ───────────────────────────────────────────────────────────

export function loadEditorSettings(): EditorSettings {
  try {
    const raw = localStorage.getItem(KEY_EDITOR_SETTINGS);
    if (raw) return mergeEditorSettings(JSON.parse(raw));
    // Migrate: pull known fields from the first saved project's settings if present.
    const tabsRaw = localStorage.getItem(KEY_TABS) ?? localStorage.getItem(KEY_AUTOSAVE);
    if (tabsRaw) {
      const parsed = JSON.parse(tabsRaw);
      const src = (parsed?.tabs?.[0]?.project?.settings ?? parsed?.settings) as Partial<EditorSettings> | undefined;
      if (src) return mergeEditorSettings(src);
    }
  } catch {
    // corrupt storage
  }
  return mergeEditorSettings(DEFAULT_EDITOR_SETTINGS);
}

type Loose = Record<string, unknown>;
const isPlain = (v: unknown): v is Loose => !!v && typeof v === "object" && !Array.isArray(v);

/** `next` over `stored`, keeping keys `next` doesn't have (recursively in plain objects). */
export function mergeKeepingUnknown(stored: unknown, next: Loose): Loose {
  if (!isPlain(stored)) return next;
  const out: Loose = { ...stored };
  for (const [k, v] of Object.entries(next)) out[k] = isPlain(v) && isPlain(stored[k]) ? mergeKeepingUnknown(stored[k], v) : v;
  return out;
}

/** Store the settings. Other editor versions share them, so settings this version doesn't know are kept. */
export function saveEditorSettings(settings: EditorSettings): void {
  try {
    let stored: unknown = null;
    try { stored = JSON.parse(localStorage.getItem(KEY_EDITOR_SETTINGS) ?? "null"); } catch { /* corrupt: replace */ }
    localStorage.setItem(KEY_EDITOR_SETTINGS, JSON.stringify(mergeKeepingUnknown(stored, settings as unknown as Loose)));
  } catch {
    // storage quota — silent
  }
}
