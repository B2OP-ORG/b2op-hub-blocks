// Projects as real folders on disk (File System Access API), in the layout of
// serialize.ts. Writes only what changed since the last read / write and only
// ever deletes files it wrote itself (never e.g. a .git folder). Remembers
// modification times so edits made outside the editor can be noticed.

import { MANIFEST_NAME, ORIGINALS_DIR, entriesToProject, parseManifest, projectToEntries, type EntriesImport, type Manifest } from "../serialize";
import { loadProjectAssets, sha256Hex } from "../assets";
import { sanitizeFilename } from "../../utils/sanitize";
import type { MultiFileProject } from "../format";
import { t } from "../../i18n";

const SKIP_DIRS = new Set(["__pycache__", "node_modules", ".git", ".venv", ".idea", ".vscode"]);
const MAX_FILES = 2000;
const MAX_FILE_BYTES = 16 * 1024 * 1024;

/** What the editor last read / wrote in a project folder. */
interface DiskState {
  /** Path → content hash of what's on disk (as far as the editor knows). */
  written: Map<string, string>;
  /** Path → lastModified seen. */
  mtimes: Map<string, number>;
  /** Folders the project had. */
  dirs: Set<string>;
}

/** Per project folder (keyed by a caller-chosen key, e.g. root id + dir). */
const states = new Map<string, DiskState>();

export function forgetDiskState(key: string): void {
  states.delete(key);
}

/** FNV-1a over bytes: cheap change detection. */
function hashBytes(b: Uint8Array): string {
  let h = 0x811c9dc5;
  for (let i = 0; i < b.length; i++) {
    h ^= b[i];
    h = Math.imul(h, 0x01000193);
  }
  return (h >>> 0).toString(16) + ":" + b.length;
}

const skipDir = (name: string) => SKIP_DIRS.has(name) || (name.startsWith(".") && name !== ORIGINALS_DIR);
const skipFile = (name: string, inOriginals: boolean) => !inOriginals && name.startsWith(".");

interface Walked {
  files: Map<string, Uint8Array>;
  mtimes: Map<string, number>;
  dirs: string[];
}

async function walk(dir: FileSystemDirectoryHandle, prefix: string, out: Walked, readBytes: boolean): Promise<void> {
  for await (const [name, h] of dir.entries()) {
    const path = prefix + name;
    if (h.kind === "directory") {
      if (skipDir(name)) continue;
      out.dirs.push(path);
      await walk(h as FileSystemDirectoryHandle, path + "/", out, readBytes);
      continue;
    }
    if (skipFile(name, prefix.startsWith(ORIGINALS_DIR + "/"))) continue;
    if (out.mtimes.size >= MAX_FILES) throw new Error(t("storage.errors.tooManyFiles", { max: MAX_FILES }));
    const file = await (h as FileSystemFileHandle).getFile();
    out.mtimes.set(path, file.lastModified);
    if (!readBytes) continue;
    if (file.size > MAX_FILE_BYTES) continue;
    out.files.set(path, new Uint8Array(await file.arrayBuffer()));
  }
}

export interface DiskRead extends EntriesImport {
  /** The folder had no manifest id: `idFallback` was used. */
  newId: boolean;
}

/**
 * Read a project folder. The id comes from the manifest, else `idFallback`.
 * `reuseIds` keeps file ids of paths that already exist (reloading).
 */
export async function readProjectDir(
  dir: FileSystemDirectoryHandle,
  key: string,
  opts: { idFallback: string; reuseIds?: ReadonlyMap<string, string> },
): Promise<DiskRead> {
  const w: Walked = { files: new Map(), mtimes: new Map(), dirs: [] };
  await walk(dir, "", w, true);
  const imp = await entriesToProject(w.files, dir.name, sha256Hex, { dirs: w.dirs, reuseIds: opts.reuseIds });
  const hasId = typeof imp.manifest?.id === "string" && !!imp.manifest.id;
  if (!hasId) imp.project.id = opts.idFallback;
  const written = new Map<string, string>();
  for (const [path, bytes] of w.files) written.set(path, hashBytes(bytes));
  states.set(key, { written, mtimes: w.mtimes, dirs: new Set(w.dirs) });
  return { ...imp, newId: !hasId };
}

async function dirHandle(root: FileSystemDirectoryHandle, path: string, cache: Map<string, FileSystemDirectoryHandle>): Promise<FileSystemDirectoryHandle> {
  if (!path) return root;
  const hit = cache.get(path);
  if (hit) return hit;
  const i = path.lastIndexOf("/");
  const parent = await dirHandle(root, i < 0 ? "" : path.slice(0, i), cache);
  const h = await parent.getDirectoryHandle(path.slice(i + 1), { create: true });
  cache.set(path, h);
  return h;
}

/** Write a project into its folder: changed files only; files it wrote before and no longer has are removed. */
export async function writeProjectDir(dir: FileSystemDirectoryHandle, key: string, p: MultiFileProject): Promise<void> {
  const assets = await loadProjectAssets(p.files).catch(() => new Map<string, Uint8Array>());
  const { files, emptyDirs } = projectToEntries(p, assets);
  const state = states.get(key) ?? { written: new Map(), mtimes: new Map(), dirs: new Set<string>() };
  const cache = new Map<string, FileSystemDirectoryHandle>();
  const dirs = new Set<string>(emptyDirs);
  for (const path of files.keys()) {
    const segs = path.split("/");
    for (let i = 1; i < segs.length; i++) dirs.add(segs.slice(0, i).join("/"));
  }
  for (const d of [...dirs].sort()) await dirHandle(dir, d, cache);

  for (const [path, bytes] of files) {
    const h = hashBytes(bytes);
    if (state.written.get(path) === h) continue;
    const i = path.lastIndexOf("/");
    const parent = await dirHandle(dir, i < 0 ? "" : path.slice(0, i), cache);
    const fh = await parent.getFileHandle(path.slice(i + 1), { create: true });
    const ws = await fh.createWritable();
    await ws.write(bytes as Uint8Array<ArrayBuffer>);
    await ws.close();
    state.written.set(path, h);
    try { state.mtimes.set(path, (await fh.getFile()).lastModified); } catch { /* ignore */ }
  }

  for (const path of [...state.written.keys()]) {
    if (files.has(path)) continue;
    const i = path.lastIndexOf("/");
    try {
      const parent = await dirHandle(dir, i < 0 ? "" : path.slice(0, i), cache);
      await parent.removeEntry(path.slice(i + 1));
    } catch { /* already gone */ }
    state.written.delete(path);
    state.mtimes.delete(path);
  }
  // Folders the project dropped: remove when empty (deepest first).
  for (const d of [...state.dirs].filter((x) => !dirs.has(x)).sort((a, b) => b.length - a.length)) {
    const i = d.lastIndexOf("/");
    try {
      const parent = i < 0 ? dir : await dir.getDirectoryHandle(d.slice(0, i)).catch(() => null);
      await parent?.removeEntry(d.slice(i + 1));
    } catch { /* not empty / gone */ }
  }
  state.dirs = dirs;
  states.set(key, state);
}

/** Whether files in the folder changed since the editor last read / wrote it. */
export async function diskChanged(dir: FileSystemDirectoryHandle, key: string): Promise<boolean> {
  const state = states.get(key);
  if (!state) return false;
  const w: Walked = { files: new Map(), mtimes: new Map(), dirs: [] };
  await walk(dir, "", w, false);
  if (w.mtimes.size !== state.mtimes.size) return true;
  for (const [path, t] of w.mtimes) if (state.mtimes.get(path) !== t) return true;
  return false;
}

/** The folder's manifest, if it has one. */
export async function readManifest(dir: FileSystemDirectoryHandle): Promise<Manifest | null> {
  try {
    const f = await (await dir.getFileHandle(MANIFEST_NAME)).getFile();
    return parseManifest(new Uint8Array(await f.arrayBuffer()));
  } catch {
    return null;
  }
}

/** A folder counts as a project when it has a manifest or a .py file at its top level. */
export async function looksLikeProject(dir: FileSystemDirectoryHandle): Promise<boolean> {
  for await (const [name, h] of dir.entries()) {
    if (h.kind !== "file") continue;
    if (name === MANIFEST_NAME || name.endsWith(".py")) return true;
  }
  return false;
}

export interface WorkspaceEntry {
  dir: string;
  handle: FileSystemDirectoryHandle;
  manifest: Manifest | null;
  /** Last modification of the manifest / main.py (for sorting / display). */
  updatedAt: string;
}

/** Project subfolders of a workspace folder. */
export async function listWorkspace(root: FileSystemDirectoryHandle): Promise<WorkspaceEntry[]> {
  const out: WorkspaceEntry[] = [];
  for await (const [name, h] of root.entries()) {
    if (h.kind !== "directory" || skipDir(name)) continue;
    const d = h as FileSystemDirectoryHandle;
    if (!(await looksLikeProject(d))) continue;
    let updatedAt = new Date(0).toISOString();
    for (const n of [MANIFEST_NAME, "main.py"]) {
      try {
        const t = (await (await d.getFileHandle(n)).getFile()).lastModified;
        if (t) { updatedAt = new Date(t).toISOString(); break; }
      } catch { /* missing */ }
    }
    out.push({ dir: name, handle: d, manifest: await readManifest(d), updatedAt });
  }
  return out.sort((a, b) => a.dir.localeCompare(b.dir));
}

/** Create a new, uniquely named project subfolder for `title`. */
export async function createProjectDir(root: FileSystemDirectoryHandle, title: string): Promise<FileSystemDirectoryHandle> {
  const base = sanitizeFilename(title) || "project";
  const taken = new Set<string>();
  for await (const name of root.keys()) taken.add(name.toLowerCase());
  let name = base;
  for (let n = 2; taken.has(name.toLowerCase()); n++) name = `${base}_${n}`;
  return root.getDirectoryHandle(name, { create: true });
}
