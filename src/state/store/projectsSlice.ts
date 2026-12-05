import type { StateCreator } from "zustand";
import { newMultiFileProject, normalizeProject, type AnyProject, type FileMode, type MultiFileProject } from "../../project/format";
import { mergeFiles, deriveProject, touch, type NewFileInput } from "../../project/ops";
import { metaOf, saveProjectIndex, type ProjectMeta } from "../../project/storage";
import { changedOnDisk, diskKey, flushSaves, loadFrom, loadNow, removeFrom, rootHandle, saveNow, saveTo, savePending } from "../../project/backends/repo";
import { createProjectDir, forgetDiskState } from "../../project/backends/folder";
import { isGuest } from "../../project/backends/guest";
import { LOCAL, isOnDisk, type ProjectSource } from "../../project/backends/types";
import { sanitizeFilename } from "../../utils/sanitize";
import { activate, projectHelpers, sourceIn, updateMeta } from "./helpers";
import type { AppState } from "./types";
import { newId } from "../../utils/id";
import { APP_VERSION, majorMinor, projectCompat, stampVersion } from "../../version/versions";

/** Where a new project goes: this browser, the guest session, or a new subfolder of a workspace. */
export type NewProjectTarget = { kind: "local" } | { kind: "workspace"; rootId: string };

export interface ProjectsSlice {
  /** Metadata of every known project (this browser / guest session + open folders). */
  projects: ProjectMeta[];
  /** Active project. `openFileIds`/`activeFileId` below are the live copies. */
  mfp: MultiFileProject;
  openFileIds: string[];
  activeFileId: string;
  /** Guest session: projects are in memory only (see project/backends/guest.ts). */
  guest: boolean;

  // ── Derived from the active file ────────────────────────────────────────
  project: AnyProject;
  pythonPreview: string;
  /**
   * Bumped when the active file's content is replaced from outside its editor
   * (file loaded over it, project re-read from disk, mode change). Part of the
   * editor's React key: the editor reloads instead of saving its stale copy
   * over the new content (Blockly reads the file only when it mounts).
   */
  editorEpoch: number;

  createProject: (title: string, kind: FileMode, target?: NewProjectTarget) => Promise<string>;
  /**
   * Open another project (folder projects are read from disk). Resolves to
   * whether it opened; "cancelled" when it's from another editor version and
   * the user didn't migrate it (see setProjectVersionGate).
   */
  switchProject: (id: string) => Promise<boolean | "cancelled">;
  renameProject: (id: string, title: string) => string | null;
  duplicateProject: (id: string) => Promise<void>;
  /** Remove a project (a workspace project's folder is deleted from disk). */
  deleteProject: (id: string) => Promise<void>;
  /** Store a new project (new id, title made unique). Resolves to its id. */
  importProject: (p: MultiFileProject, activate?: boolean, target?: NewProjectTarget | ProjectSource) => Promise<string>;
  /**
   * Add files to a project. Existing paths are replaced when `overwrite`,
   * otherwise renamed with a suffix. Returns the ids of the added files (none
   * for a folder project that isn't open: that one is written in the background).
   */
  addFilesToProject: (projectId: string, files: NewFileInput[], overwrite: boolean) => string[];
  /** A project by id when available right away: the open one, or one stored in this browser / guest session. */
  getProject: (id: string) => MultiFileProject | null;
  /** A project by id from wherever it lives. */
  loadAnyProject: (id: string) => Promise<MultiFileProject | null>;
  /** Where a project is stored. */
  sourceOf: (id: string) => ProjectSource;
  /** Save the active project (and the index). Folder projects are written in the background. */
  persist: () => void;
  /** Whether the open project has edits not written yet. */
  hasUnsavedChanges: () => boolean;
  /** Title unique among projects by SD-folder name. */
  uniqueProjectTitle: (title: string, exceptId?: string) => string;
  /** Replace the project list of one disk root (after listing it); `null` removes them. */
  setRootProjects: (rootId: string, metas: ProjectMeta[] | null) => void;
  /**
   * The open folder project changed on disk: "reloaded" (no edits here, read
   * again), "conflict" (edits on both sides; ask), or "none".
   */
  checkDiskChanges: () => Promise<"none" | "reloaded" | "conflict">;
  /** Read the open folder project from disk again (editor changes not yet written are lost). */
  reloadFromDisk: () => Promise<void>;
  /** Write every file of the open folder project again (keep the editor's version over changes on disk). */
  overwriteDisk: () => void;
  /** Stop saving until the page reloads (clearing data / switching to a guest session). */
  freezeStorage: () => void;
  /**
   * Move a project into a workspace folder (it keeps its id, so upload records
   * and role bindings follow), or copy it there (`copy`: new id). Moving writes
   * the new folder first, then removes the original; a project folder opened on
   * its own is only taken off the list (its files stay). Resolves to the id in
   * the workspace, or null when nothing was done.
   */
  moveProjectTo: (id: string, target: { kind: "workspace"; rootId: string }, copy?: boolean) => Promise<string | null>;
}

const guest = isGuest();
const _initial = newMultiFileProject(guest ? "Guest project" : "My project");
const HOME: ProjectSource = guest ? { kind: "memory" } : LOCAL;
if (guest) saveTo(_initial, HOME);

/** The mfp object last handed to persist(): anything else is unsaved. */
let lastSaved: MultiFileProject | null = null;
/** Set by freezeStorage(): nothing is saved any more (the page is about to reload). */
let frozen = false;

/** What to do with a project saved by another major.minor editor version. */
export type VersionGateResult = "migrate" | "cancel";
let versionGate: (p: MultiFileProject) => Promise<VersionGateResult> = async () => "cancel";

/**
 * Ask the user about a project from another editor version before opening it
 * (the UI may also switch the editor to the project's version and resolve "cancel").
 * "migrate" is only honoured for projects older than this editor.
 */
export function setProjectVersionGate(fn: (p: MultiFileProject) => Promise<VersionGateResult>): void {
  versionGate = fn;
}

/** Thrown when an action would rewrite a project saved by a newer editor version. */
export class NewerProjectError extends Error {
  constructor(title: string, version: string) {
    super(`"${title}" was saved by editor version ${version}, newer than this one (${APP_VERSION}). Open it in ${majorMinor(version)} to change it.`);
  }
}

export const createProjectsSlice: StateCreator<AppState, [], [], ProjectsSlice> = (set, get) => {
  const { snapshot, mutateStored } = projectHelpers(set, get);
  const saveIndex = () => { if (!get().guest && !frozen) saveProjectIndex(get().projects, get().mfp.id); };

  /** Resolve a target to a source, creating a workspace subfolder when needed. */
  const placeFor = async (target: NewProjectTarget | ProjectSource | undefined, title: string): Promise<ProjectSource> => {
    if (!target || target.kind === "local") return HOME;
    if (target.kind === "workspace" && !("dir" in target)) {
      const root = rootHandle(target.rootId);
      if (!root) throw new Error("The workspace folder isn't open any more. Reconnect it in the Projects tab.");
      const dir = await createProjectDir(root, title);
      return { kind: "workspace", rootId: target.rootId, dir: dir.name };
    }
    return target as ProjectSource;
  };

  /** Load a project, its id forced to the listed one (a copied folder may repeat another's manifest id). */
  const load = async (id: string): Promise<MultiFileProject | null> => {
    const src = get().sourceOf(id);
    const p = loadNow(id, src) ?? await loadFrom(id, src);
    return p ? { ...p, id } : null;
  };

  return {
    projects: [metaOf(_initial, guest ? HOME : undefined)],
    guest,
    ...activate(_initial),

    sourceOf: (id) => sourceIn(get().projects, id),

    uniqueProjectTitle: (title, exceptId) => {
      const clean = title.trim() || "Untitled";
      const taken = (c: string) => get().projects.some((p) => p.id !== exceptId && sanitizeFilename(p.title) === sanitizeFilename(c));
      if (!taken(clean)) return clean;
      for (let n = 2; ; n++) {
        const c = `${clean} ${n}`;
        if (!taken(c)) return c;
      }
    },

    persist: () => {
      if (frozen) return;
      const s = get();
      lastSaved = s.mfp;
      const snap = snapshot();
      saveTo(snap, s.sourceOf(snap.id));
      set({ projects: updateMeta(get().projects, snap) });
      saveIndex();
    },

    hasUnsavedChanges: () => get().mfp !== lastSaved || savePending(get().sourceOf(get().mfp.id)),

    createProject: async (title, kind, target) => {
      const mfp = newMultiFileProject(get().uniqueProjectTitle(title), kind);
      return get().importProject(mfp, true, target);
    },

    importProject: async (p, activateIt = true, target) => {
      const norm = normalizeProject(p) ?? newMultiFileProject();
      if (norm.version && projectCompat(norm.version) === "newer") throw new NewerProjectError(norm.title, norm.version);
      const title = get().uniqueProjectTitle(norm.title);
      const src = await placeFor(target, title);
      // An imported / copied older project becomes this version's (its source stays as it was).
      const mfp = { ...norm, id: newId(), title, version: stampVersion(norm.version) };
      get().persist();
      saveTo(mfp, src);
      const projects = [...get().projects, metaOf(mfp, src)];
      if (activateIt) {
        lastSaved = mfp;
        set({ projects, ...activate(mfp) });
      } else {
        set({ projects });
      }
      saveIndex();
      return mfp.id;
    },

    switchProject: async (id) => {
      if (id === get().mfp.id) return true;
      if (!get().projects.some((m) => m.id === id)) return false;
      get().persist();
      let target = await load(id);
      if (!target) return false;
      const compat = projectCompat(target.version);
      if (compat !== "same") {
        if (compat === "newer" || (await versionGate(target)) !== "migrate") return "cancelled";
        target = { ...target, version: APP_VERSION };
      }
      lastSaved = compat === "same" ? target : null;
      set(activate(target));
      set({ projects: updateMeta(get().projects, target) });
      if (compat !== "same") get().persist(); // write the migrated project
      saveIndex();
      return true;
    },

    renameProject: (id, title) => {
      const clean = title.trim();
      if (!clean) return "Name cannot be empty.";
      const unique = get().uniqueProjectTitle(clean, id);
      if (unique !== clean) return `A project whose folder name matches "${clean}" already exists.`;
      const meta = get().projects.find((m) => m.id === id);
      if (meta?.version && projectCompat(meta.version) === "newer") return new NewerProjectError(meta.title, meta.version).message;
      if (id === get().mfp.id) {
        set((s) => ({ mfp: touch(s.mfp, { title: clean }) }));
        get().persist();
      } else {
        set((s) => ({ projects: s.projects.map((m) => (m.id === id ? { ...m, title: clean } : m)) }));
        void mutateStored(id, (p) => touch(p, { title: clean }));
      }
      // Upload records refer to the old SD folder; a rename means a fresh folder.
      get().clearUploads(id);
      return null;
    },

    duplicateProject: async (id) => {
      const src = await get().loadAnyProject(id);
      if (!src) return;
      const idMap = new Map(src.files.map((f) => [f.id, newId()]));
      const copy: MultiFileProject = {
        ...src,
        title: src.title + " copy",
        files: src.files.map((f) => ({ ...f, id: idMap.get(f.id)! })),
        openFileIds: src.openFileIds.map((x) => idMap.get(x)!).filter(Boolean),
        activeFileId: idMap.get(src.activeFileId) ?? "",
        createdAt: new Date().toISOString(),
      };
      // A workspace project's copy goes next to it; anything else into this browser.
      const from = get().sourceOf(id);
      await get().importProject(copy, false, from.kind === "workspace" ? { kind: "workspace", rootId: from.rootId } : undefined);
    },

    deleteProject: async (id) => {
      const src = get().sourceOf(id);
      await removeFrom(id, src);
      // A project folder opened on its own: forgetting the project forgets the folder.
      if (src.kind === "folder") await get().forgetRoot(src.rootId, true);
      get().forgetProjectDevices(id);
      const projects = get().projects.filter((p) => p.id !== id);
      if (id !== get().mfp.id) {
        set({ projects });
        saveIndex();
        return;
      }
      // Open another project: one available right away first.
      set({ projects });
      const order = [...projects].sort((a, b) => Number(isOnDisk(a.source)) - Number(isOnDisk(b.source)));
      for (const m of order) {
        const next = await load(m.id).catch(() => null);
        if (!next) continue;
        lastSaved = next;
        set(activate(next));
        saveIndex();
        return;
      }
      const fresh = newMultiFileProject(guest ? "Guest project" : "My project");
      saveTo(fresh, HOME);
      lastSaved = fresh;
      set({ projects: [...get().projects, metaOf(fresh, guest ? HOME : undefined)], ...activate(fresh) });
      saveIndex();
    },

    getProject: (id) => (id === get().mfp.id ? snapshot() : loadNow(id, get().sourceOf(id))),

    loadAnyProject: async (id) => {
      if (id === get().mfp.id) return snapshot();
      const p = await load(id);
      // Copying / moving / uploading it would rewrite it in this version's format.
      if (p?.version && projectCompat(p.version) === "newer") throw new NewerProjectError(p.title, p.version);
      return p;
    },

    addFilesToProject: (projectId, files, overwrite) => {
      const s = get();
      if (projectId === s.mfp.id) {
        const { mfp, ids } = mergeFiles(s.mfp, files, overwrite);
        // Reload the editor if the active file was overwritten.
        const replaced = ids.includes(s.activeFileId);
        set({
          mfp, project: deriveProject(mfp, s.activeFileId),
          pythonPreview: replaced ? "" : s.pythonPreview,
          editorEpoch: replaced ? s.editorEpoch + 1 : s.editorEpoch,
        });
        return ids;
      }
      let added: string[] = [];
      void mutateStored(projectId, (p) => {
        const r = mergeFiles(p, files, overwrite);
        added = r.ids;
        return r.mfp;
      });
      // Set synchronously for projects stored in this browser / guest session.
      return added;
    },

    setRootProjects: (rootId, metas) => set((s) => {
      const keep = s.projects.filter((m) => !(isOnDisk(m.source) && m.source.rootId === rootId) || m.id === s.mfp.id);
      const add = (metas ?? []).filter((m) => !keep.some((k) => k.id === m.id));
      return { projects: [...keep, ...add] };
    }),

    checkDiskChanges: async () => {
      const src = get().sourceOf(get().mfp.id);
      // Our own write in flight would look like an outside change.
      if (!isOnDisk(src) || savePending(src) || !(await changedOnDisk(src))) return "none";
      if (get().hasUnsavedChanges()) return "conflict";
      await get().reloadFromDisk();
      return "reloaded";
    },

    reloadFromDisk: async () => {
      const s = get();
      const id = s.mfp.id;
      const src = s.sourceOf(id);
      if (!isOnDisk(src)) return;
      await flushSaves().catch(() => {});
      const reuse = new Map(s.mfp.files.map((f) => [f.name, f.id]));
      const p = await loadFrom(id, src, reuse);
      if (!p) return;
      const ids = new Set(p.files.map((f) => f.id));
      const openFileIds = get().openFileIds.filter((x) => ids.has(x));
      const activeFileId = ids.has(get().activeFileId) ? get().activeFileId : (openFileIds[0] ?? "");
      const next = { ...p, id, openFileIds, activeFileId };
      lastSaved = next;
      set(activate(next));
      set({ projects: updateMeta(get().projects, next) });
    },

    freezeStorage: () => { frozen = true; },

    moveProjectTo: async (id, target, copy = false) => {
      const from = get().sourceOf(id);
      const sameRoot = from.kind === "workspace" && from.rootId === target.rootId;
      if (sameRoot && !copy) return null;
      if (id === get().mfp.id) get().persist();
      await flushSaves();
      const p = await get().loadAnyProject(id);
      if (!p) throw new Error("Project not found.");
      if (copy) return get().importProject(p, false, target);

      const dest = await placeFor(target, p.title);
      await saveNow({ ...p, id }, dest);
      let leftover: string | null = null;
      try {
        await removeFrom(id, from);
        if (from.kind === "folder") await get().forgetRoot(from.rootId, true);
      } catch (e) {
        leftover = (e as Error).message;
      }
      if (id === get().mfp.id) lastSaved = get().mfp;
      set({ projects: updateMeta(get().projects.filter((m) => m.id !== id), { ...p, id }, dest) });
      saveIndex();
      if (leftover) throw new Error(`The project was copied, but the original couldn't be removed: ${leftover}`);
      return id;
    },

    overwriteDisk: () => {
      const s = get();
      const src = s.sourceOf(s.mfp.id);
      if (!isOnDisk(src)) return;
      forgetDiskState(diskKey(src));
      get().persist();
    },
  };
};
