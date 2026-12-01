// Folders on disk the user opened (workspace = folder of projects, folder =
// one project). Their handles are kept in IndexedDB so they are listed again
// next time; the browser asks for permission again each session.

export type RootKind = "workspace" | "folder";

export interface FolderRoot {
  id: string;
  kind: RootKind;
  /** Folder name as the browser reports it (no full path). */
  name: string;
  handle: FileSystemDirectoryHandle;
  addedAt: string;
}

const DB_NAME = "b2op-handles";
const STORE = "roots";

function req<T>(r: IDBRequest<T>): Promise<T> {
  return new Promise((resolve, reject) => {
    r.onsuccess = () => resolve(r.result);
    r.onerror = () => reject(r.error);
  });
}

let dbPromise: Promise<IDBDatabase> | null = null;
function db(): Promise<IDBDatabase> {
  dbPromise ??= new Promise((resolve, reject) => {
    const open = indexedDB.open(DB_NAME, 1);
    open.onupgradeneeded = () => open.result.createObjectStore(STORE, { keyPath: "id" });
    open.onsuccess = () => resolve(open.result);
    open.onerror = () => { dbPromise = null; reject(open.error); };
  });
  return dbPromise;
}

/** Where roots are kept; swapped for memory in tests and guest sessions. */
export interface RootStore {
  list(): Promise<FolderRoot[]>;
  put(r: FolderRoot): Promise<void>;
  remove(id: string): Promise<void>;
}

export const indexedDbRoots: RootStore = {
  async list() {
    try {
      const tx = (await db()).transaction(STORE, "readonly");
      return (await req(tx.objectStore(STORE).getAll())) as FolderRoot[];
    } catch {
      return [];
    }
  },
  async put(r) {
    const tx = (await db()).transaction(STORE, "readwrite");
    await req(tx.objectStore(STORE).put(r));
  },
  async remove(id) {
    const tx = (await db()).transaction(STORE, "readwrite");
    await req(tx.objectStore(STORE).delete(id));
  },
};

export function memoryRoots(): RootStore {
  const m = new Map<string, FolderRoot>();
  return {
    list: async () => [...m.values()],
    put: async (r) => { m.set(r.id, r); },
    remove: async (id) => { m.delete(id); },
  };
}

/** Forget every stored handle (Clear my data). */
export function deleteHandleDb(): Promise<void> {
  dbPromise = null;
  return new Promise((resolve) => {
    const r = indexedDB.deleteDatabase(DB_NAME);
    r.onsuccess = r.onerror = r.onblocked = () => resolve();
  });
}

/** Shown where folders can't be opened. */
export const NO_FS = "Opening folders needs Chrome or Edge on a computer.";

/** Whether the browser can open folders (File System Access API, Chromium). */
export function folderAccessSupported(): boolean {
  return typeof window !== "undefined" && typeof window.showDirectoryPicker === "function";
}

/** Current permission for read / write access ("granted" when the API has no permission model). */
export async function permissionOf(h: FileSystemHandle): Promise<PermissionState> {
  try {
    return h.queryPermission ? await h.queryPermission({ mode: "readwrite" }) : "granted";
  } catch {
    return "denied";
  }
}

/** Ask for read / write access (needs a user gesture). */
export async function requestAccess(h: FileSystemHandle): Promise<boolean> {
  try {
    return (h.requestPermission ? await h.requestPermission({ mode: "readwrite" }) : "granted") === "granted";
  } catch {
    return false;
  }
}
