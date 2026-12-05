// Editor versions. The server keeps every deployed build under v/<version>/
// next to a versions.json index and a small loader index.html at the root
// (written by deploy/receive.sh). The loader opens the version saved in
// localStorage (or the latest on the first visit); this build then checks the
// index for a newer one and lets the user switch between all of them.

export const APP_VERSION: string = __APP_VERSION__;

/** Version the loader opens (shared with the loader script in deploy/receive.sh). */
export const VERSION_KEY = "b2op.version";
/** Newer version the user chose to skip: not offered again until a newer one. */
export const SKIP_KEY = "b2op.skipVersion";

export interface VersionEntry {
  version: string;
  /** Deploy timestamp (UTC, 20261205T120000Z). */
  date?: string;
}

export interface VersionIndex {
  latest: string;
  /** Newest first. */
  versions: VersionEntry[];
}

/** Site root of a versioned build (the path before v/<version>/), or null when not served that way (dev, preview). */
export function versionRoot(pathname = location.pathname): string | null {
  const m = /^(.*\/)v\/[^/]+\/(?:index\.html)?$/.exec(pathname);
  return m ? m[1] : null;
}

/** Whether this build runs from the versioned layout (version switching works). */
export function versioned(): boolean {
  return versionRoot() !== null;
}

function storageGet(key: string): string | null {
  try { return localStorage.getItem(key); } catch { return null; }
}

function storageSet(key: string, value: string | null) {
  try {
    if (value === null) localStorage.removeItem(key);
    else localStorage.setItem(key, value);
  } catch { /* storage unavailable */ }
}

export const savedVersion = () => storageGet(VERSION_KEY);
export const skippedVersion = () => storageGet(SKIP_KEY);
export const skipVersion = (v: string) => storageSet(SKIP_KEY, v);

/** Numeric dotted compare ("2.10.0" > "2.9.1"); a pre-release suffix sorts before its release. */
export function compareVersions(a: string, b: string): number {
  const split = (v: string) => {
    const [core, pre] = v.split(/-(.*)/s, 2);
    return { nums: core.split(".").map((n) => parseInt(n, 10) || 0), pre: pre ?? "" };
  };
  const x = split(a), y = split(b);
  for (let i = 0; i < Math.max(x.nums.length, y.nums.length); i++) {
    const d = (x.nums[i] ?? 0) - (y.nums[i] ?? 0);
    if (d) return Math.sign(d);
  }
  if (x.pre === y.pre) return 0;
  if (!x.pre) return 1;
  if (!y.pre) return -1;
  return x.pre < y.pre ? -1 : 1;
}

function parseIndex(raw: unknown): VersionIndex | null {
  if (!raw || typeof raw !== "object") return null;
  const r = raw as { latest?: unknown; versions?: unknown };
  if (typeof r.latest !== "string" || !Array.isArray(r.versions)) return null;
  const versions = r.versions
    .filter((e): e is VersionEntry => !!e && typeof e === "object" && typeof (e as VersionEntry).version === "string")
    .map((e) => ({ version: e.version, date: typeof e.date === "string" ? e.date : undefined }))
    .sort((a, b) => compareVersions(b.version, a.version));
  return { latest: r.latest, versions };
}

/** The server's version index; null when not versioned or unreachable. */
export async function fetchVersionIndex(): Promise<VersionIndex | null> {
  const root = versionRoot();
  if (root === null) return null;
  try {
    const res = await fetch(`${root}versions.json`, { cache: "no-store" });
    if (!res.ok) return null;
    return parseIndex(await res.json());
  } catch {
    return null;
  }
}

/** Remember `v` for the loader and open it. */
export function switchToVersion(v: string) {
  const root = versionRoot();
  if (root === null) return;
  storageSet(VERSION_KEY, v);
  location.assign(`${root}v/${encodeURIComponent(v)}/`);
}

/** The newer version to offer, if any (not skipped, newer than this build). */
export function offeredUpdate(index: VersionIndex, current = APP_VERSION, skipped = skippedVersion()): string | null {
  if (compareVersions(index.latest, current) <= 0) return null;
  if (skipped && compareVersions(skipped, index.latest) >= 0) return null;
  return index.latest;
}

/**
 * First visit straight to a version URL (no loader): remember this version so
 * the loader keeps opening it.
 */
export function rememberCurrentIfUnset() {
  if (versioned() && !savedVersion()) storageSet(VERSION_KEY, APP_VERSION);
}

// ── Project versions ─────────────────────────────────────────────────────────
// Each saved project records the editor version that saved it. Versions with
// the same major.minor are compatible; a project from another major.minor is
// only opened after asking (migrate / open in its version / cancel).

/** "2.8" of "2.8.3-beta.1". */
export function majorMinor(v: string): string {
  const [maj = "0", min = "0"] = v.split("-")[0].split(".");
  return `${parseInt(maj, 10) || 0}.${parseInt(min, 10) || 0}`;
}

export type ProjectCompat = "same" | "newer" | "older";

/** How a project saved by `projectVersion` relates to editor `editor` (no version: saved before projects were versioned → same). */
export function projectCompat(projectVersion: string | undefined, editor = APP_VERSION): ProjectCompat {
  if (!projectVersion) return "same";
  const c = compareVersions(majorMinor(projectVersion), majorMinor(editor));
  return c > 0 ? "newer" : c < 0 ? "older" : "same";
}

/** Version to record when `editor` saves a compatible project: the higher of the two. */
export function stampVersion(projectVersion: string | undefined, editor = APP_VERSION): string {
  return projectVersion && projectCompat(projectVersion, editor) === "same" && compareVersions(projectVersion, editor) > 0
    ? projectVersion : editor;
}

/** Highest deployed version that is compatible with `v` (same major.minor), or null. */
export function nearestDeployed(index: VersionIndex, v: string): string | null {
  const mm = majorMinor(v);
  return index.versions.map((e) => e.version).filter((x) => majorMinor(x) === mm)
    .sort((a, b) => compareVersions(b, a))[0] ?? null;
}
