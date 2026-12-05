import type { StateCreator } from "zustand";
import { indexedDbRoots, memoryRoots, permissionOf, requestAccess, type FolderRoot, type RootKind, type RootStore } from "../../project/backends/handles";
import { listWorkspace, looksLikeProject, readManifest } from "../../project/backends/folder";
import { diskFallbackId, dropRootHandle, flushSaves, setRootHandle } from "../../project/backends/repo";
import { isGuest } from "../../project/backends/guest";
import { loadActiveProjectId, type ProjectMeta } from "../../project/storage";
import type { ProjectSource } from "../../project/backends/types";
import { isOnDisk } from "../../project/backends/types";
import { newId } from "../../utils/id";
import type { AppState } from "./types";

/** An opened folder as the Projects tab shows it. */
export interface RootInfo {
  id: string;
  kind: RootKind;
  name: string;
  /** ready: listed; permission: the browser needs a click to allow access again; error: listing failed. */
  status: "ready" | "permission" | "loading" | "error";
  error?: string;
}

const roots: RootStore = isGuest() ? memoryRoots() : indexedDbRoots;

export interface FoldersSlice {
  folderRoots: RootInfo[];
  /** List remembered folders (startup); reopens the project that was open last when it lives in one. */
  restoreRoots: () => Promise<void>;
  /** Add a folder the user picked. A "folder" root holding one project opens it. Resolves to the root id. */
  addRoot: (handle: FileSystemDirectoryHandle, kind: RootKind) => Promise<string>;
  /** Ask for access again (needs a click), then list it. */
  reconnectRoot: (id: string) => Promise<boolean>;
  /** List a root's projects again. */
  refreshRoot: (id: string) => Promise<void>;
  /** Stop showing a folder (nothing on disk changes). `keepActive`: the caller takes care of the open project. */
  forgetRoot: (id: string, keepActive?: boolean) => Promise<void>;
}

export const createFoldersSlice: StateCreator<AppState, [], [], FoldersSlice> = (set, get) => {
  const handles = new Map<string, FolderRoot>();
  const patchRoot = (id: string, p: Partial<RootInfo>) =>
    set((s) => ({ folderRoots: s.folderRoots.map((r) => (r.id === id ? { ...r, ...p } : r)) }));

  /** Project metas of a root (reads manifests only, not whole projects). */
  const list = async (r: FolderRoot): Promise<ProjectMeta[]> => {
    const used = new Set(get().projects.filter((m) => !(isOnDisk(m.source) && m.source.rootId === r.id)).map((m) => m.id));
    const meta = (src: Extract<ProjectSource, { rootId: string }>, manifestId: string | undefined, title: string, updatedAt: string, version?: unknown): ProjectMeta => {
      // A copied folder repeats the original's manifest id: fall back to a path-based one.
      const id = manifestId && !used.has(manifestId) ? manifestId : diskFallbackId(src);
      used.add(id);
      return { id, title, updatedAt, fileCount: -1, source: src, ...(typeof version === "string" && version ? { version } : {}) };
    };
    if (r.kind === "folder") {
      const m = await readManifest(r.handle);
      return [meta({ kind: "folder", rootId: r.id }, m?.id, m?.title || r.name, new Date().toISOString(), m?.editorVersion)];
    }
    return (await listWorkspace(r.handle)).map((e) =>
      meta({ kind: "workspace", rootId: r.id, dir: e.dir }, e.manifest?.id, e.manifest?.title || e.dir, e.updatedAt, e.manifest?.editorVersion));
  };

  const load = async (r: FolderRoot): Promise<void> => {
    patchRoot(r.id, { status: "loading", error: undefined });
    try {
      setRootHandle(r.id, r.handle);
      get().setRootProjects(r.id, await list(r));
      patchRoot(r.id, { status: "ready" });
    } catch (e) {
      patchRoot(r.id, { status: "error", error: (e as Error).message });
    }
  };

  const addInfo = (r: FolderRoot, status: RootInfo["status"]) => {
    handles.set(r.id, r);
    set((s) => ({ folderRoots: [...s.folderRoots.filter((x) => x.id !== r.id), { id: r.id, kind: r.kind, name: r.name, status }] }));
  };

  return {
    folderRoots: [],

    restoreRoots: async () => {
      const stored = await roots.list();
      for (const r of stored) addInfo(r, (await permissionOf(r.handle)) === "granted" ? "loading" : "permission");
      await Promise.all(stored.filter((r) => get().folderRoots.find((x) => x.id === r.id)?.status === "loading").map(load));
      // Reopen the project that was open last when it lives in a folder.
      const last = loadActiveProjectId();
      if (last && last !== get().mfp.id && get().projects.some((m) => m.id === last && isOnDisk(m.source))) {
        await get().switchProject(last).catch(() => false);
      }
    },

    addRoot: async (handle, kind) => {
      // The same folder again: reuse its root.
      for (const r of handles.values()) {
        if (r.kind === kind && await r.handle.isSameEntry(handle).catch(() => false)) {
          await get().reconnectRoot(r.id);
          return r.id;
        }
      }
      const r: FolderRoot = { id: newId(), kind, name: handle.name, handle, addedAt: new Date().toISOString() };
      await roots.put(r).catch(() => { /* still usable this session */ });
      addInfo(r, "loading");
      await load(r);
      return r.id;
    },

    reconnectRoot: async (id) => {
      const r = handles.get(id);
      if (!r) return false;
      if (!(await requestAccess(r.handle))) {
        patchRoot(id, { status: "permission" });
        return false;
      }
      await load(r);
      return true;
    },

    refreshRoot: async (id) => {
      const r = handles.get(id);
      if (r) await load(r);
    },

    forgetRoot: async (id, keepActive = false) => {
      handles.delete(id);
      await roots.remove(id).catch(() => {});
      set((st) => ({ folderRoots: st.folderRoots.filter((r) => r.id !== id) }));
      const inRoot = (m: ProjectMeta) => isOnDisk(m.source) && m.source.rootId === id;
      const s = get();
      const active = s.projects.find((m) => m.id === s.mfp.id);
      if (!keepActive && active && inRoot(active)) {
        // Move off the project first (it is saved into the folder one last time).
        const other = s.projects.find((m) => !inRoot(m));
        if (other) await get().switchProject(other.id);
      }
      set((st) => ({ projects: st.projects.filter((m) => !inRoot(m) || m.id === st.mfp.id && !keepActive) }));
      await flushSaves().catch(() => {});
      dropRootHandle(id);
    },
  };
};

/** Whether a picked folder holds one project (vs a folder of projects). */
export async function pickedFolderKind(h: FileSystemDirectoryHandle): Promise<"project" | "workspace" | "empty"> {
  if (await looksLikeProject(h)) return "project";
  const ws = await listWorkspace(h);
  return ws.length ? "workspace" : "empty";
}
