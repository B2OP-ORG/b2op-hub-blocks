import type { AnyProject, MultiFileProject, ProjectFile } from "./format";
import { parseProject, DEFAULT_SETTINGS, normalizeProject, withBlocksHeader } from "./format";
import { sanitizeFilename } from "../utils/sanitize";
import { newId } from "../utils/id";
import type { ProjectSource } from "./backends/types";
import { storageReadOnly } from "./dataVersion";

// ── Backing store ─────────────────────────────────────────────────────────────
// localStorage; when it holds data from a newer editor version (dataVersion.ts),
// writes go to an in-memory overlay instead, so this tab still sees its own
// changes but the stored data stays as the newer version left it.

/** Key → value written this session (null: removed). Only used when read-only. */
const overlay = new Map<string, string | null>();

function lsGet(key: string): string | null {
  if (overlay.has(key)) return overlay.get(key) ?? null;
  return localStorage.getItem(key);
}

function lsSet(key: string, value: string): void {
  if (storageReadOnly()) overlay.set(key, value);
  else localStorage.setItem(key, value);
}

function lsRemove(key: string): void {
  if (storageReadOnly()) overlay.set(key, null);
  else localStorage.removeItem(key);
}

// ── Keys ──────────────────────────────────────────────────────────────────────

const KEY_PROJECT_INDEX = "b2op.projects";
const projectKey = (id: string) => `b2op.project.${id}`;

// Legacy keys (read-only, for migration; never deleted).
const KEY_AUTOSAVE = "b2op.autosave";
const KEY_TABS = "b2op.tabs";
const KEY_PROJECT_V3 = "b2op.project.v3";
const KEY_OPEN_FILES = "b2op.openFiles";

// ── Project index ─────────────────────────────────────────────────────────────

export interface ProjectMeta {
  id: string;
  title: string;
  updatedAt: string;
  /** -1: not known yet (a folder project that wasn't opened). */
  fileCount: number;
  /** Where it is stored (missing: this browser). */
  source?: ProjectSource;
}

interface ProjectIndex {
  version: 1;
  activeProjectId: string;
  projects: ProjectMeta[];
}

export function metaOf(p: MultiFileProject, source?: ProjectSource): ProjectMeta {
  return { id: p.id, title: p.title, updatedAt: p.updatedAt, fileCount: p.files.length, ...(source && source.kind !== "local" ? { source } : {}) };
}

/** Whether a project is stored in this browser's localStorage. */
export const isLocalMeta = (m: ProjectMeta) => !m.source || m.source.kind === "local";

/** Id of the project that was open last (may live in a folder on disk). */
export function loadActiveProjectId(): string | null {
  return readIndex()?.activeProjectId ?? null;
}

export interface LoadedWorkspace {
  projects: ProjectMeta[];
  active: MultiFileProject;
}

function readIndex(): ProjectIndex | null {
  try {
    const raw = lsGet(KEY_PROJECT_INDEX);
    if (!raw) return null;
    const idx = JSON.parse(raw) as ProjectIndex;
    if (idx.version !== 1 || !Array.isArray(idx.projects)) return null;
    return idx;
  } catch {
    return null;
  }
}

function writeIndex(projects: ProjectMeta[], activeProjectId: string): void {
  try {
    const idx: ProjectIndex = { version: 1, activeProjectId, projects };
    lsSet(KEY_PROJECT_INDEX, JSON.stringify(idx));
  } catch { /* quota */ }
}

export function loadProject(id: string): MultiFileProject | null {
  try {
    const raw = lsGet(projectKey(id));
    if (!raw) return null;
    return normalizeProject(JSON.parse(raw));
  } catch {
    return null;
  }
}

/** Persist one project. Returns false when storage is full / unavailable. */
export function saveProject(p: MultiFileProject): boolean {
  try {
    lsSet(projectKey(p.id), JSON.stringify(p));
    return true;
  } catch {
    return false;
  }
}

export function removeProject(id: string): void {
  try { lsRemove(projectKey(id)); } catch { /* ignore */ }
}

/** Store the index of this browser's projects (other metas in `projects` are left out) and the open project. */
export function saveProjectIndex(projects: ProjectMeta[], activeProjectId: string): void {
  writeIndex(projects.filter(isLocalMeta).map(({ source: _s, ...m }) => m), activeProjectId);
}

/**
 * Load the project list and the active project. Migrates from the older
 * single-project storage formats on first run. Returns null when nothing is
 * stored (fresh install) — the caller then creates a default project.
 */
export function loadWorkspace(): LoadedWorkspace | null {
  const idx = readIndex();
  if (idx && idx.projects.length > 0) {
    // Drop index entries whose data is gone.
    const projects = idx.projects.filter((m) => {
      try { return lsGet(projectKey(m.id)) != null; } catch { return false; }
    });
    const activeId = projects.some((m) => m.id === idx.activeProjectId) ? idx.activeProjectId : projects[0]?.id;
    const active = activeId ? loadProject(activeId) : null;
    if (active) return { projects, active };
  }

  const migrated = migrateLegacy();
  if (!migrated) return null;
  saveProject(migrated);
  const projects = [metaOf(migrated)];
  writeIndex(projects, migrated.id);
  return { projects, active: migrated };
}

interface SavedTabs {
  version: 1;
  tabs: Array<{ project: unknown; devicePath?: string }>;
  activeIndex: number;
}

/** Build a project from the pre-multi-project storage keys, if any exist. */
export function migrateLegacy(): MultiFileProject | null {
  try {
    const raw = lsGet(KEY_PROJECT_V3);
    if (raw) {
      const mfp = normalizeProject(JSON.parse(raw));
      if (mfp && mfp.files.length > 0) {
        try {
          const openRaw = lsGet(KEY_OPEN_FILES);
          if (openRaw) {
            const saved = JSON.parse(openRaw) as { openFileIds: string[]; activeFileId: string };
            const valid = (saved.openFileIds ?? []).filter((id) => mfp.files.some((f) => f.id === id));
            if (valid.length > 0) {
              mfp.openFileIds = valid;
              mfp.activeFileId = valid.includes(saved.activeFileId) ? saved.activeFileId : valid[0];
            }
          }
        } catch { /* corrupt */ }
        return mfp;
      }
    }

    const files: ProjectFile[] = [];
    let title = "Untitled";
    let settings = { ...DEFAULT_SETTINGS };
    const tabsRaw = lsGet(KEY_TABS);
    if (tabsRaw) {
      const saved = JSON.parse(tabsRaw) as SavedTabs;
      if (saved.version === 1 && Array.isArray(saved.tabs)) {
        for (const entry of saved.tabs) {
          const result = parseProject(entry.project);
          if (!result) continue;
          files.push(legacyToFile(result.project));
        }
      }
    }
    if (files.length === 0) {
      const legacy = lsGet(KEY_AUTOSAVE);
      if (legacy) {
        const result = parseProject(JSON.parse(legacy));
        if (result && !result.stale) {
          files.push(legacyToFile(result.project));
          title = result.project.title;
          settings = result.project.settings;
        }
      }
    }
    if (files.length === 0) return null;
    // De-duplicate names.
    const seen = new Set<string>();
    for (const f of files) {
      let n = f.name, i = 1;
      while (seen.has(n)) n = f.name.replace(/\.py$/, `_${i++}.py`);
      f.name = n;
      seen.add(n);
    }
    return normalizeProject({
      format: "b2op-hub-v3",
      version: "3.0.0",
      title,
      settings,
      files,
      openFileIds: [files[0].id],
      activeFileId: files[0].id,
    });
  } catch {
    return null;
  }
}

function legacyToFile(p: AnyProject): ProjectFile {
  const name = sanitizeFilename(p.title) + ".py";
  return p.type === "blocks"
    ? { id: newId(), name, content: withBlocksHeader(p.workspace, ""), mode: "blocks" }
    : { id: newId(), name, content: p.source, mode: "python" };
}

/** Asset hashes used by any stored project (for gcAssets). */
export function referencedAssetHashes(extra: readonly MultiFileProject[] = []): Set<string> {
  const out = new Set<string>();
  const add = (p: MultiFileProject | null) => {
    for (const f of p?.files ?? []) {
      if (f.asset) out.add(f.asset.hash);
      if (f.asset?.source) out.add(f.asset.source.hash);
    }
  };
  for (const m of readIndex()?.projects ?? []) add(loadProject(m.id));
  for (const p of extra) add(p);
  return out;
}
