import type { StateCreator } from "zustand";
import type { AppState } from "./types";

// Per-browser state linking projects to physical devices (not saved in the
// project, which travels to other computers and hubs):
//   uploads  — what was last uploaded to each device (change detection)
//   bindings — which device plays each role of a multi-device project
// Both are keyed by project id, then device key (see device/drivers/identity.ts),
// and loaded from localStorage on first use.

/** path → fileHash() of what was last uploaded. */
export type UploadHashes = Record<string, string>;

const uploadKey = (projectId: string) => `b2op.upload.${projectId}`;
const bindKey = (projectId: string) => `b2op.roleBind.${projectId}`;

function readJson<T>(key: string): T | null {
  try {
    const raw = localStorage.getItem(key);
    return raw ? JSON.parse(raw) as T : null;
  } catch {
    return null;
  }
}

function writeJson(key: string, value: unknown): void {
  try {
    if (value && typeof value === "object" && Object.keys(value).length === 0) localStorage.removeItem(key);
    else localStorage.setItem(key, JSON.stringify(value));
  } catch { /* quota / private mode */ }
}

export interface TargetsSlice {
  /** projectId → deviceKey → hashes. Read through uploadsFor(). */
  uploads: Record<string, Record<string, UploadHashes>>;
  /** projectId → roleId → deviceKey. Read through bindingsFor(). */
  roleBindings: Record<string, Record<string, string>>;

  /** Upload records of a project (loaded on first use). */
  uploadsFor: (projectId: string) => Record<string, UploadHashes>;
  /** Record uploaded file hashes for one device; `reset` drops that device's earlier record first. */
  recordUpload: (projectId: string, deviceKey: string, hashes: UploadHashes, reset?: boolean) => void;
  /** Forget every upload record of a project (e.g. its SD folder changed). */
  clearUploads: (projectId: string) => void;
  /** Forget what any project uploaded to one device (e.g. its files were deleted). */
  forgetDeviceUploads: (deviceKey: string) => void;

  /** Role bindings of a project (loaded on first use). */
  bindingsFor: (projectId: string) => Record<string, string>;
  /** Bind a role to a device, or unbind it (`null`). */
  bindRole: (projectId: string, roleId: string, deviceKey: string | null) => void;

  /** Forget uploads and bindings of a deleted project. */
  forgetProjectDevices: (projectId: string) => void;
}

// Reads of records not yet loaded into the store, cached so selectors get a
// stable object (a fresh one per call would re-render forever).
const readCache = new Map<string, unknown>();
function cachedRead<T extends object>(key: string): T {
  if (!readCache.has(key)) readCache.set(key, readJson<T>(key) ?? {});
  return readCache.get(key) as T;
}

export const createTargetsSlice: StateCreator<AppState, [], [], TargetsSlice> = (set, get) => {
  const loadUploads = (id: string) => {
    const cur = get().uploads[id];
    if (cur) return cur;
    const loaded = cachedRead<Record<string, UploadHashes>>(uploadKey(id));
    readCache.delete(uploadKey(id));
    set((s) => ({ uploads: { ...s.uploads, [id]: loaded } }));
    return loaded;
  };
  const loadBindings = (id: string) => {
    const cur = get().roleBindings[id];
    if (cur) return cur;
    const loaded = cachedRead<Record<string, string>>(bindKey(id));
    readCache.delete(bindKey(id));
    set((s) => ({ roleBindings: { ...s.roleBindings, [id]: loaded } }));
    return loaded;
  };

  return {
    uploads: {},
    roleBindings: {},

    uploadsFor: (id) => get().uploads[id] ?? cachedRead<Record<string, UploadHashes>>(uploadKey(id)),

    recordUpload: (id, deviceKey, hashes, reset = false) => {
      const cur = loadUploads(id);
      const next = { ...cur, [deviceKey]: { ...(reset ? {} : cur[deviceKey] ?? {}), ...hashes } };
      set((s) => ({ uploads: { ...s.uploads, [id]: next } }));
      writeJson(uploadKey(id), next);
    },

    clearUploads: (id) => {
      readCache.delete(uploadKey(id));
      set((s) => ({ uploads: { ...s.uploads, [id]: {} } }));
      writeJson(uploadKey(id), {});
    },

    forgetDeviceUploads: (deviceKey) => {
      const ids = new Set(Object.keys(get().uploads));
      try {
        for (let i = 0; i < localStorage.length; i++) {
          const k = localStorage.key(i);
          if (k?.startsWith(uploadKey(""))) ids.add(k.slice(uploadKey("").length));
        }
      } catch { /* storage unavailable */ }
      for (const id of ids) {
        const cur = loadUploads(id);
        if (!cur[deviceKey]) continue;
        const next = { ...cur };
        delete next[deviceKey];
        set((s) => ({ uploads: { ...s.uploads, [id]: next } }));
        writeJson(uploadKey(id), next);
      }
    },

    bindingsFor: (id) => get().roleBindings[id] ?? cachedRead<Record<string, string>>(bindKey(id)),

    bindRole: (id, roleId, deviceKey) => {
      const next = { ...loadBindings(id) };
      if (deviceKey) next[roleId] = deviceKey;
      else delete next[roleId];
      set((s) => ({ roleBindings: { ...s.roleBindings, [id]: next } }));
      writeJson(bindKey(id), next);
    },

    forgetProjectDevices: (id) => {
      readCache.delete(uploadKey(id));
      readCache.delete(bindKey(id));
      set((s) => {
        const uploads = { ...s.uploads };
        const roleBindings = { ...s.roleBindings };
        delete uploads[id];
        delete roleBindings[id];
        return { uploads, roleBindings };
      });
      writeJson(uploadKey(id), {});
      writeJson(bindKey(id), {});
    },
  };
};
