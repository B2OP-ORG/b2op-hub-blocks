// Load / save / remove a project wherever it lives (see ProjectSource):
// this browser (sync localStorage), the guest session (memory) or a folder on
// disk (async, writes queued and coalesced per project).

import { loadProject, removeProject, saveProject } from "../storage";
import { storeAssets } from "../assets";
import type { MultiFileProject } from "../format";
import { diskChanged, forgetDiskState, readProjectDir, writeProjectDir } from "./folder";
import type { ProjectSource } from "./types";
import { APP_VERSION, majorMinor, projectCompat, stampVersion } from "../../version/versions";

// ── Disk roots (handles live here, not in the store) ─────────────────────────

const rootHandles = new Map<string, FileSystemDirectoryHandle>();

export function setRootHandle(id: string, h: FileSystemDirectoryHandle): void {
  rootHandles.set(id, h);
}

export function dropRootHandle(id: string): void {
  rootHandles.delete(id);
}

export function rootHandle(id: string): FileSystemDirectoryHandle | undefined {
  return rootHandles.get(id);
}

type DiskSource = Extract<ProjectSource, { rootId: string }>;

/** Key of a project folder's disk state (root + subfolder). */
export function diskKey(s: DiskSource): string {
  return s.kind === "workspace" ? `${s.rootId}/${s.dir}` : s.rootId;
}

/** Id a disk project gets when its manifest has none (stable across sessions). */
export function diskFallbackId(s: DiskSource): string {
  return `fs:${diskKey(s)}`;
}

async function dirOf(s: DiskSource): Promise<FileSystemDirectoryHandle> {
  const root = rootHandles.get(s.rootId);
  if (!root) throw new Error("The folder isn't open any more. Reconnect it in the Projects tab.");
  return s.kind === "workspace" ? root.getDirectoryHandle(s.dir) : root;
}

// ── Guest session ────────────────────────────────────────────────────────────

const memory = new Map<string, MultiFileProject>();

export function memoryProjects(): MultiFileProject[] {
  return [...memory.values()];
}

// ── Load / save / remove ─────────────────────────────────────────────────────

/**
 * Read a project. Disk projects: their images go into the asset store, and
 * `reuseIds` keeps file ids for paths that exist already (reload).
 */
export async function loadFrom(id: string, s: ProjectSource, reuseIds?: ReadonlyMap<string, string>): Promise<MultiFileProject | null> {
  switch (s.kind) {
    case "local": return loadProject(id);
    case "memory": return memory.get(id) ?? null;
    default: {
      const dir = await dirOf(s);
      const r = await readProjectDir(dir, diskKey(s), { idFallback: diskFallbackId(s), reuseIds });
      await storeAssets(r.assets);
      return r.project;
    }
  }
}

/** Sync read when possible (this browser / guest session), else null. */
export function loadNow(id: string, s: ProjectSource): MultiFileProject | null {
  if (s.kind === "local") return loadProject(id);
  if (s.kind === "memory") return memory.get(id) ?? null;
  return null;
}

type SaveErrorHandler = (projectTitle: string, err: Error) => void;
let onSaveError: SaveErrorHandler = (t, e) => console.error(`[save] ${t}:`, e);

export function setSaveErrorHandler(h: SaveErrorHandler): void {
  onSaveError = h;
}

interface Queue {
  running: Promise<void> | null;
  /** Latest snapshot waiting for the running write to finish. */
  next: MultiFileProject | null;
}
const queues = new Map<string, Queue>();

async function drain(key: string, s: DiskSource): Promise<void> {
  const q = queues.get(key)!;
  while (q.next) {
    const p = q.next;
    q.next = null;
    try {
      await writeProjectDir(await dirOf(s), key, p);
    } catch (e) {
      onSaveError(p.title, e as Error);
    }
  }
  q.running = null;
}

/**
 * The project as this editor version writes it: a compatible one is stamped
 * with this version (or its newer patch); an older one keeps its version (it was
 * only copied / moved, not migrated). A newer one is never written: this
 * version may have dropped what the newer one stored.
 */
export function versionedForSave(p: MultiFileProject): MultiFileProject {
  const compat = projectCompat(p.version);
  if (compat === "newer") {
    throw new Error(`It was saved by editor version ${p.version}, newer than this one (${APP_VERSION}). Open it in ${majorMinor(p.version!)} to change it.`);
  }
  return compat === "same" ? { ...p, version: stampVersion(p.version) } : p;
}

/**
 * Save a project. This browser / guest: right away (false when storage is
 * full). Disk: queued; consecutive saves while a write runs collapse into one.
 */
export function saveTo(project: MultiFileProject, s: ProjectSource): boolean {
  let p: MultiFileProject;
  try {
    p = versionedForSave(project);
  } catch (e) {
    onSaveError(project.title, e as Error);
    return false;
  }
  switch (s.kind) {
    case "local": return saveProject(p);
    case "memory": memory.set(p.id, p); return true;
    default: {
      const key = diskKey(s);
      let q = queues.get(key);
      if (!q) { q = { running: null, next: null }; queues.set(key, q); }
      q.next = p;
      q.running ??= drain(key, s);
      return true;
    }
  }
}

/** Save and wait until it's written; throws when it can't be (unlike saveTo, which reports errors later). */
export async function saveNow(p: MultiFileProject, s: ProjectSource): Promise<void> {
  if (s.kind === "local" || s.kind === "memory") {
    versionedForSave(p); // throws for a newer project
    if (!saveTo(p, s)) throw new Error("This browser's storage is full.");
    return;
  }
  await flushSaves();
  await writeProjectDir(await dirOf(s), diskKey(s), versionedForSave(p));
}

/** Whether a disk write of this project is queued or running. */
export function savePending(s: ProjectSource): boolean {
  if (s.kind !== "folder" && s.kind !== "workspace") return false;
  const q = queues.get(diskKey(s));
  return !!q && (!!q.running || !!q.next);
}

/** Resolves when every queued disk write has finished. */
export async function flushSaves(): Promise<void> {
  for (;;) {
    const running = [...queues.values()].map((q) => q.running).filter((r): r is Promise<void> => !!r);
    if (running.length === 0) return;
    await Promise.all(running);
  }
}

/**
 * Remove a project from where it lives. A workspace project's folder is
 * deleted from disk; a single project folder is only forgotten (callers drop the root).
 */
export async function removeFrom(id: string, s: ProjectSource): Promise<void> {
  switch (s.kind) {
    case "local": removeProject(id); return;
    case "memory": memory.delete(id); return;
    case "workspace": {
      const root = rootHandles.get(s.rootId);
      if (!root) throw new Error("The workspace folder isn't open any more. Reconnect it in the Projects tab.");
      await root.removeEntry(s.dir, { recursive: true });
      forgetDiskState(diskKey(s));
      return;
    }
    case "folder":
      forgetDiskState(diskKey(s));
      return;
  }
}

/** Whether a disk project's files changed outside the editor since it last read / wrote them. */
export async function changedOnDisk(s: ProjectSource): Promise<boolean> {
  if (s.kind !== "folder" && s.kind !== "workspace") return false;
  try {
    return await diskChanged(await dirOf(s), diskKey(s));
  } catch {
    return false;
  }
}
