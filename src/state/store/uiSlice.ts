import type { StateCreator } from "zustand";
import { migrateTabId, type SidebarTabId } from "../../settings/editorSettings";
import { loadPythonPreview, loadSidebarLayout, savePythonPreview, saveSidebarLayout, type PythonPanelKind, type PythonPreviewLayout, type PythonPreviewLayouts } from "../../settings/storage";
import { reorder } from "./helpers";
import { EXAMPLE_PREVIEW_ID, type AppState, type ExtraTab } from "./types";

/** Board the firmware updater opens for. */
export interface FirmwarePageTarget {
  boardName: string;
  boardVersion: string;
  /**
   * Opened from a device's update prompt: the board is the device's own, so
   * the picker is hidden behind a "Change board" button (with a warning).
   */
  lockBoard?: boolean;
}

/** Sidebar layout and extra (non-file) editor tabs. */
export interface UiSlice {
  sidebarTab: SidebarTabId;
  sidebarCollapsed: boolean;
  sidebarWidth: number;
  setSidebarTab: (t: SidebarTabId) => void;
  /** Activate a tab and make sure the sidebar is expanded. */
  openSidebarTab: (t: SidebarTabId) => void;
  setSidebarCollapsed: (v: boolean) => void;
  setSidebarWidth: (w: number) => void;

  /** Read-only Python panel right of the blocks / scene editor; one state per editor type. */
  pyPanel: PythonPreviewLayouts;
  setPyPanel: (kind: PythonPanelKind, patch: Partial<PythonPreviewLayout>) => void;

  // ── App-level pages ─────────────────────────────────────────────────────
  showSettings: boolean;
  setShowSettings: (v: boolean) => void;
  /** Firmware updater page for a board model / revision ("" = unknown: the page explains). */
  firmwarePage: FirmwarePageTarget | null;
  openFirmwarePage: (board: FirmwarePageTarget | null) => void;
  /** Console shows only this device's lines (null: all). REPL input goes to it (else the active device). */
  consoleDevice: string | null;
  setConsoleDevice: (key: string | null) => void;
  /** Projects being moved / copied into a workspace (project id → what and where). */
  projectOps: Record<string, { kind: "move" | "copy"; rootId: string }>;
  setProjectOp: (id: string, op: { kind: "move" | "copy"; rootId: string } | null) => void;
  /** Hubs & device dialog. */
  showHubs: boolean;
  setShowHubs: (v: boolean) => void;
  /** Device whose Inspector is pinned (null: follows the active device). */
  inspectorPin: string | null;
  setInspectorPin: (key: string | null) => void;

  // ── Extra (non-file) editor tabs: doc pages, example previews ───────────
  /** Session-only; not stored in the project. */
  extraTabs: ExtraTab[];
  /** When set, the workspace shows this extra tab instead of the active file. */
  activeExtraTab: string | null;
  /** Open (or focus) an extra tab. Example previews share one slot. */
  openExtraTab: (t: ExtraTab) => void;
  closeExtraTab: (id: string) => void;
  updateExtraTab: (id: string, patch: Partial<Omit<ExtraTab, "id">>) => void;
  closeOtherExtraTabs: (id: string) => void;
  /** Reorder extra tabs: move `id` before (or `after`) `targetId`. */
  moveExtraTab: (id: string, targetId: string, after: boolean) => void;
}

export const createUiSlice: StateCreator<AppState, [], [], UiSlice> = (set, get) => {
  const sidebarLayout = loadSidebarLayout();
  const saveLayout = () => {
    const s = get();
    saveSidebarLayout({ activeTab: s.sidebarTab, collapsed: s.sidebarCollapsed, width: s.sidebarWidth });
  };

  return {
    sidebarTab: migrateTabId(sidebarLayout.activeTab) ?? "explorer",
    sidebarCollapsed: sidebarLayout.collapsed,
    sidebarWidth: sidebarLayout.width,
    setSidebarTab: (sidebarTab) => { set({ sidebarTab }); saveLayout(); },
    openSidebarTab: (sidebarTab) => { set({ sidebarTab, sidebarCollapsed: false }); saveLayout(); },
    setSidebarCollapsed: (sidebarCollapsed) => { set({ sidebarCollapsed }); saveLayout(); },
    setSidebarWidth: (sidebarWidth) => { set({ sidebarWidth }); saveLayout(); },

    showSettings: false,
    setShowSettings: (showSettings) => set({ showSettings }),
    firmwarePage: null,
    openFirmwarePage: (firmwarePage) => set({ firmwarePage }),
    consoleDevice: null,
    setConsoleDevice: (consoleDevice) => set({ consoleDevice }),
    projectOps: {},
    setProjectOp: (id, op) => set((s) => {
      const projectOps = { ...s.projectOps };
      if (op) projectOps[id] = op;
      else delete projectOps[id];
      return { projectOps };
    }),
    showHubs: false,
    setShowHubs: (showHubs) => set({ showHubs }),
    inspectorPin: null,
    setInspectorPin: (inspectorPin) => set({ inspectorPin }),

    pyPanel: loadPythonPreview(),
    setPyPanel: (kind, patch) => {
      const cur = get().pyPanel;
      const pyPanel = { ...cur, [kind]: { ...cur[kind], ...patch } };
      set({ pyPanel });
      savePythonPreview(pyPanel);
    },

    extraTabs: [],
    activeExtraTab: null,
    openExtraTab: (t) => set((s) => {
      const tab = t.kind === "example" ? { ...t, id: EXAMPLE_PREVIEW_ID } : t;
      const idx = s.extraTabs.findIndex((x) => x.id === tab.id);
      const extraTabs = idx === -1 ? [...s.extraTabs, tab] : s.extraTabs.map((x, i) => (i === idx ? tab : x));
      return { extraTabs, activeExtraTab: tab.id };
    }),
    closeExtraTab: (id) => set((s) => {
      const idx = s.extraTabs.findIndex((x) => x.id === id);
      if (idx === -1) return {};
      const extraTabs = s.extraTabs.filter((x) => x.id !== id);
      if (s.activeExtraTab !== id) return { extraTabs };
      // Fall back to a neighbouring extra tab, else to the active file.
      const next = extraTabs[Math.min(idx, extraTabs.length - 1)];
      return { extraTabs, activeExtraTab: s.activeFileId ? null : (next?.id ?? null) };
    }),
    updateExtraTab: (id, patch) => set((s) => ({ extraTabs: s.extraTabs.map((x) => (x.id === id ? { ...x, ...patch } : x)) })),
    closeOtherExtraTabs: (id) => set((s) => ({ extraTabs: s.extraTabs.filter((x) => x.id === id), activeExtraTab: s.extraTabs.some((x) => x.id === id) ? id : null })),
    moveExtraTab: (id, targetId, after) => set((s) => {
      const extraTabs = reorder(s.extraTabs, (x) => x.id, id, targetId, after);
      return extraTabs === s.extraTabs ? {} : { extraTabs };
    }),
  };
};
