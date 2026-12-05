// Project ⇄ plain files. One layout shared by the zip export, project folders
// on disk and the copy on the hub's SD card:
//
//   main.py, lib/x.py, img.png …     the project files, as they are
//   b2op-project.json                manifest: title, id, hub bindings, modes, folders, settings
//   .b2op-originals/<sha256>         full images that image files were cropped from (optional)

import { strFromU8, strToU8 } from "fflate";
import type { FileMode, ImageSource, MultiFileProject, ProjectFile, ProjectSettings, HubBinding, UnassignedEntry } from "./format";
import { DEFAULT_SETTINGS, binaryTypeOf, newMultiFileProject, normalizeProject } from "./format";
import { normalizeRelPath } from "./paths";
import { newId } from "../utils/id";

export const MANIFEST_NAME = "b2op-project.json";
/** Folder of the full images that image files were cropped / scaled from (not project files). */
export const ORIGINALS_DIR = ".b2op-originals";

/** The originals folder or something in it: editor data, not part of the project. */
export const isOriginalsPath = (p: string) => p === ORIGINALS_DIR || p.startsWith(ORIGINALS_DIR + "/");

export const MANIFEST_FORMAT = "b2op-project";
export const MANIFEST_VERSION = 3;

/**
 * b2op-project.json. Version 1 (format "b2op-project-zip", zip exports) had no
 * id / targets; version 2 had roles (`targets`), version 3 hub bindings (`hubs`).
 * The hub firmware reads `hubs` to find the file it runs (by its chip id).
 */
export interface Manifest {
  format: typeof MANIFEST_FORMAT | "b2op-project-zip";
  version: number;
  /** Stable project id (upload records are keyed by it; hubs scope their messages by it). v2+. */
  id?: string;
  title: string;
  settings: ProjectSettings;
  /** path → explicit editor mode (only when set). */
  modes: Record<string, FileMode>;
  folders: string[];
  /** Roles of a multi-device project (v2 only; migrated to `hubs` on load). */
  targets?: unknown[];
  /** Which hub (chip id) runs which file. v3+. */
  hubs?: HubBinding[];
  /** Files of old roles still waiting for a hub. v3+. */
  unassigned?: UnassignedEntry[];
  /** path → the original an image file was made from (bytes in ORIGINALS_DIR/<hash>). */
  sources?: Record<string, ImageSource>;
  /** Editor version that saved the project (MultiFileProject.version). */
  editorVersion?: string;
}

// Copy into this realm's Uint8Array: fflate tells files from folders via `instanceof`.
const u8 = (s: string) => new Uint8Array(strToU8(s));

export interface SerializeOptions {
  /** Include the full images image files were cropped from (default true). The hub copy leaves them out. */
  originals?: boolean;
  /** Write the project id into the manifest (default true; zip exports are copies and leave it out). */
  withId?: boolean;
}

/** The manifest of a project. */
export function manifestOf(p: MultiFileProject, opts: SerializeOptions = {}, sources: Record<string, ImageSource> = {}): Manifest {
  const modes: Record<string, FileMode> = {};
  for (const f of p.files) if (!f.asset && f.mode) modes[f.name] = f.mode;
  return {
    format: MANIFEST_FORMAT,
    version: MANIFEST_VERSION,
    ...(opts.withId === false ? {} : { id: p.id }),
    title: p.title,
    settings: p.settings,
    modes,
    folders: p.folders,
    ...(p.hubs.length ? { hubs: p.hubs } : {}),
    ...(p.unassigned?.length ? { unassigned: p.unassigned } : {}),
    ...(Object.keys(sources).length ? { sources } : {}),
    ...(p.version ? { editorVersion: p.version } : {}),
  };
}

export function manifestText(m: Manifest): string {
  return JSON.stringify(m, null, 2) + "\n";
}

export interface ProjectEntries {
  /** Path → bytes (project files, manifest, originals). */
  files: Map<string, Uint8Array>;
  /** Folders without files (to create explicitly). */
  emptyDirs: string[];
}

/**
 * The project as files. `assets`: bytes of its binary files by hash (see
 * loadProjectAssets); a binary file whose bytes are missing is left out.
 */
export function projectToEntries(p: MultiFileProject, assets: ReadonlyMap<string, Uint8Array> = new Map(), opts: SerializeOptions = {}): ProjectEntries {
  const files = new Map<string, Uint8Array>();
  const sources: Record<string, ImageSource> = {};
  const originals = opts.originals !== false;
  for (const f of p.files) {
    if (f.asset) {
      const bytes = assets.get(f.asset.hash);
      if (bytes) files.set(f.name, new Uint8Array(bytes));
      const src = f.asset.source, orig = src && originals && assets.get(src.hash);
      if (bytes && src && orig) {
        sources[f.name] = src;
        files.set(`${ORIGINALS_DIR}/${src.hash}`, new Uint8Array(orig));
      }
      continue;
    }
    files.set(f.name, u8(f.content));
  }
  const emptyDirs = p.folders.filter((d) => !p.files.some((f) => f.name.startsWith(d + "/")));
  files.set(MANIFEST_NAME, u8(manifestText(manifestOf(p, opts, sources))));
  return { files, emptyDirs };
}

/** Parse a manifest (v1 or v2); null when it isn't one. */
export function parseManifest(bytes: Uint8Array | undefined): Manifest | null {
  if (!bytes) return null;
  try {
    const m = JSON.parse(strFromU8(bytes)) as Manifest;
    if (!m || typeof m !== "object") return null;
    if (m.format !== MANIFEST_FORMAT && m.format !== "b2op-project-zip") return null;
    return m;
  } catch {
    return null;
  }
}

export interface EntriesImport {
  project: MultiFileProject;
  /** Paths skipped because they aren't UTF-8 text (nor a known binary type). */
  skipped: string[];
  /** Bytes of the project's binary files by hash: put them in the asset store before using the project. */
  assets: Map<string, Uint8Array>;
  /** The manifest, when there was one. */
  manifest: Manifest | null;
}

function decodeText(bytes: Uint8Array): string | null {
  try {
    return new TextDecoder("utf-8", { fatal: true }).decode(bytes);
  } catch {
    return null;
  }
}

/**
 * Build a project from files (paths relative to the project root; "dir/"
 * keys or `dirs` are folders). The manifest's id and hub bindings are kept; file ids
 * are new unless `reuseIds` maps a path to an id (e.g. reloading a project).
 */
export async function entriesToProject(
  files: ReadonlyMap<string, Uint8Array>,
  fallbackTitle: string,
  hash: (b: Uint8Array) => Promise<string>,
  opts: { dirs?: Iterable<string>; reuseIds?: ReadonlyMap<string, string> } = {},
): Promise<EntriesImport> {
  const manifest = parseManifest(files.get(MANIFEST_NAME));
  const out: ProjectFile[] = [];
  const folders = new Set<string>(Array.isArray(manifest?.folders) ? manifest.folders.filter((d) => typeof d === "string" && !isOriginalsPath(d)) : []);
  for (const d of opts.dirs ?? []) {
    const n = normalizeRelPath(d);
    if (n && !isOriginalsPath(n)) folders.add(n);
  }
  const skipped: string[] = [];
  const assets = new Map<string, Uint8Array>();
  for (const [name, bytes] of files) {
    if (name === MANIFEST_NAME) continue;
    if (name.startsWith(ORIGINALS_DIR + "/")) {
      const id = name.slice(ORIGINALS_DIR.length + 1);
      if (/^[0-9a-f]{64}$/.test(id) && (await hash(bytes)) === id) assets.set(id, bytes);
      continue;
    }
    if (name.endsWith("/")) {
      const d = normalizeRelPath(name);
      if (d && !isOriginalsPath(d)) folders.add(d);
      continue;
    }
    const path = normalizeRelPath(name);
    if (!path) continue;
    const id = opts.reuseIds?.get(path) ?? newId();
    const type = binaryTypeOf(path);
    if (type) {
      const asset = { hash: await hash(bytes), type, size: bytes.length } as ProjectFile["asset"] & object;
      const source = manifest?.sources?.[path];
      if (source) asset.source = source;
      assets.set(asset.hash, bytes);
      out.push({ id, name: path, content: "", asset });
      continue;
    }
    const text = decodeText(bytes);
    if (text === null) { skipped.push(path); continue; }
    out.push({ id, name: path, content: text, mode: manifest?.modes?.[path] });
  }

  for (const f of out) if (f.asset?.source && !assets.has(f.asset.source.hash)) delete f.asset.source;
  out.sort((a, b) => a.name.localeCompare(b.name));

  const base = newMultiFileProject(typeof manifest?.title === "string" && manifest.title.trim() ? manifest.title : fallbackTitle);
  const first = out.find((f) => f.name === "main.py") ?? out[0];
  const { version: _fresh, ...baseRest } = base;
  const project = normalizeProject({
    ...baseRest,
    // No editorVersion: written before projects were versioned.
    ...(typeof manifest?.editorVersion === "string" && manifest.editorVersion ? { version: manifest.editorVersion } : {}),
    ...(typeof manifest?.id === "string" && manifest.id ? { id: manifest.id } : {}),
    settings: { ...DEFAULT_SETTINGS, ...(manifest?.settings ?? {}) },
    files: out,
    folders: [...folders].sort(),
    openFileIds: first ? [first.id] : [],
    activeFileId: first?.id ?? "",
    hubs: manifest?.hubs ?? [],
    unassigned: manifest?.unassigned ?? [],
    ...(manifest?.targets ? { targets: manifest.targets } : {}),
  })!;
  return { project, skipped, assets, manifest };
}
