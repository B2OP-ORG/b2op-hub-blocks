// Store-internal helpers shared by the project and file slices.

import type { StoreApi } from "zustand";
import type { MultiFileProject } from "../../project/format";
import { deriveProject } from "../../project/ops";
import { metaOf, saveProjectIndex, type ProjectMeta } from "../../project/storage";
import { loadFrom, loadNow, saveTo } from "../../project/backends/repo";
import { LOCAL, type ProjectSource } from "../../project/backends/types";
import type { AppState } from "./types";

export type SetState = StoreApi<AppState>["setState"];
export type GetState = StoreApi<AppState>["getState"];

let epoch = 0;

/**
 * Fresh state when a project becomes active (another one, or the same one
 * re-read from disk: file ids are kept then, so the editor key needs the epoch).
 */
export function activate(mfp: MultiFileProject) {
  const ids = new Set(mfp.files.map((f) => f.id));
  const openFileIds = mfp.openFileIds.filter((id) => ids.has(id));
  const activeFileId = ids.has(mfp.activeFileId) ? mfp.activeFileId : (openFileIds[0] ?? mfp.files[0]?.id ?? "");
  if (activeFileId && !openFileIds.includes(activeFileId)) openFileIds.push(activeFileId);
  return {
    mfp,
    openFileIds,
    activeFileId,
    project: deriveProject(mfp, activeFileId),
    pythonPreview: "",
    activeExtraTab: null,
    editorEpoch: ++epoch,
  };
}

export function updateMeta(projects: ProjectMeta[], p: MultiFileProject, source?: ProjectSource): ProjectMeta[] {
  const old = projects.find((x) => x.id === p.id);
  const m = metaOf(p, source ?? old?.source);
  return old ? projects.map((x) => (x.id === p.id ? m : x)) : [...projects, m];
}

/** Where a project is stored (this browser when unknown). */
export function sourceIn(projects: ProjectMeta[], id: string): ProjectSource {
  return projects.find((m) => m.id === id)?.source ?? LOCAL;
}

export function projectHelpers(set: SetState, get: GetState) {
  return {
    /** Snapshot of the active project including live tab state. */
    snapshot: (): MultiFileProject => {
      const s = get();
      return { ...s.mfp, openFileIds: s.openFileIds, activeFileId: s.activeFileId };
    },

    /**
     * Apply `fn` to a stored (non-active) project and save it. Right away for
     * this browser / guest projects; folder projects are read and written in
     * the background (resolves when done).
     */
    mutateStored: async (id: string, fn: (p: MultiFileProject) => MultiFileProject): Promise<void> => {
      const src = sourceIn(get().projects, id);
      const p = loadNow(id, src) ?? await loadFrom(id, src);
      if (!p) return;
      const next = fn({ ...p, id });
      saveTo(next, src);
      set((s) => ({ projects: updateMeta(s.projects, next) }));
      if (!get().guest) saveProjectIndex(get().projects, get().mfp.id);
    },

    /** Replace the active project and re-derive the active file view. */
    setActiveFiles: (mfp: MultiFileProject, extra: Partial<AppState> = {}) =>
      set((s) => {
        const project = deriveProject(mfp, s.activeFileId);
        return { mfp, project, ...extra };
      }),
  };
}

/** Move the item `id` to sit before (or `after`) `targetId`. Returns `list` itself when nothing changes. */
export function reorder<T>(list: T[], idOf: (x: T) => string, id: string, targetId: string, after: boolean): T[] {
  if (id === targetId) return list;
  const item = list.find((x) => idOf(x) === id);
  if (!item || !list.some((x) => idOf(x) === targetId)) return list;
  const rest = list.filter((x) => x !== item);
  const at = rest.findIndex((x) => idOf(x) === targetId) + (after ? 1 : 0);
  const next = [...rest.slice(0, at), item, ...rest.slice(at)];
  return next.every((x, i) => x === list[i]) ? list : next;
}
