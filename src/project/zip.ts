// Zip export / import of a project: the file layout of serialize.ts in a zip.

import { unzipSync, zipSync, type Zippable } from "fflate";
import type { AssetRef, MultiFileProject } from "./format";
import { entriesToProject, projectToEntries, type EntriesImport } from "./serialize";

export { MANIFEST_NAME, ORIGINALS_DIR } from "./serialize";

/**
 * Zip of the project. `assets`: bytes of its binary files by hash (see
 * loadProjectAssets); a binary file whose bytes are missing is left out.
 */
export function projectToZip(p: MultiFileProject, assets: ReadonlyMap<string, Uint8Array> = new Map()): Uint8Array {
  const { files, emptyDirs } = projectToEntries(p, assets);
  const entries: Zippable = {};
  for (const [path, bytes] of files) entries[path] = bytes;
  for (const d of emptyDirs) entries[d + "/"] = new Uint8Array(0);
  return zipSync(entries, { level: 6 });
}

export type ZipImport = Omit<EntriesImport, "manifest">;

/** Asset reference for binary bytes (hash via `hash`, e.g. sha256Hex). */
export async function assetRefFor(bytes: Uint8Array, type: string, hash: (b: Uint8Array) => Promise<string>): Promise<AssetRef> {
  return { hash: await hash(bytes), type, size: bytes.length };
}

/** Build a project from any zip. A single shared top-level folder is stripped. */
export async function zipToProject(data: Uint8Array, fallbackTitle: string, hash: (b: Uint8Array) => Promise<string>): Promise<ZipImport> {
  const raw = unzipSync(data);
  let names = Object.keys(raw).filter((n) => !n.startsWith("__MACOSX/") && !/(^|\/)\.DS_Store$/.test(n));

  // Strip a common top-level folder ("proj/main.py", "proj/lib/x.py" → "main.py", "lib/x.py").
  let prefix = "";
  const tops = new Set(names.map((n) => n.split("/")[0]));
  if (tops.size === 1 && names.every((n) => n.includes("/"))) {
    prefix = [...tops][0] + "/";
    if (!fallbackTitle || fallbackTitle === "Imported") fallbackTitle = [...tops][0];
  }
  names = names.filter((n) => n.length > prefix.length);
  const files = new Map<string, Uint8Array>(names.map((n) => [n.slice(prefix.length), raw[n]]));
  const { project, skipped, assets } = await entriesToProject(files, fallbackTitle, hash);
  return { project, skipped, assets };
}
