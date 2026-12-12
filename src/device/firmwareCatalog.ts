// Firmware the editor's updater installs, keyed by the board name / revision
// a device reports in HELLO. The catalog is fetched at runtime from the
// firmware server (the firmware repo's tools/fw_deploy.sh publishes it, with
// the images, at https://fw.b2op.com/bin/); VITE_FW_CATALOG_URL overrides it.

import { useEffect, useSyncExternalStore } from "react";

export const FW_CATALOG_URL: string = import.meta.env.VITE_FW_CATALOG_URL || "https://fw.b2op.com/bin/manifest.json";

export interface FirmwareEntry {
  /** HELLO board name ("B2OP Hub"). */
  board: string;
  /** HELLO board revision ("v1.1.0"). */
  revision: string;
  latestFwVersion: string;
  /** esp-web-tools manifest URL (absolute) of latestFwVersion. */
  manifestFile: string;
  /** Every hosted firmware version → its manifest URL. */
  versions?: Record<string, string>;
  /** Firmware repo board folder ("b2op_hub_v1.1.0"). */
  folder?: string;
  /** What the board is (shown under the selection). */
  description?: string;
  /** First step before connecting ("Turn off the hub."). */
  prepare?: string;
  /** How to get into the bootloader when the port doesn't show up. */
  bootHint?: string;
  /** Group in the updater's board list ("Generic modules"), from its board.json. */
  category?: string;
  /** Other names of the board (modules, devkits), from its board.json. */
  aliases?: string[];
}

export type FirmwareCatalogStatus = "idle" | "loading" | "ready" | "error";

let entries: readonly FirmwareEntry[] = [];
let status: FirmwareCatalogStatus = "idle";
let pending: Promise<void> | null = null;
const listeners = new Set<() => void>();

function setStatus(s: FirmwareCatalogStatus): void {
  status = s;
  listeners.forEach((l) => l());
}

const isStr = (v: unknown): v is string => typeof v === "string";

/**
 * Replace the catalog with `raw` (catalog JSON: board name → revision →
 * entry). Entries without a version or manifest URL are skipped.
 */
export function setFirmwareCatalog(raw: unknown): void {
  const out: FirmwareEntry[] = [];
  if (raw && typeof raw === "object") {
    for (const [board, revs] of Object.entries(raw as Record<string, unknown>)) {
      if (!revs || typeof revs !== "object") continue;
      for (const [revision, e] of Object.entries(revs as Record<string, Record<string, unknown>>)) {
        if (!e || !isStr(e.latestFwVersion) || !isStr(e.manifestFile)) continue;
        out.push({ ...(e as unknown as FirmwareEntry), board, revision });
      }
    }
  }
  entries = out;
  setStatus("ready");
}

/** Fetch the catalog (once; after a failure the next call retries). Rejects when it can't be loaded. */
export function loadFirmwareCatalog(): Promise<void> {
  if (status === "ready") return Promise.resolve();
  pending ??= (async () => {
    setStatus("loading");
    try {
      const res = await fetch(FW_CATALOG_URL, { cache: "no-cache" });
      if (!res.ok) throw new Error(`${FW_CATALOG_URL}: HTTP ${res.status}`);
      setFirmwareCatalog(await res.json());
    } catch (e) {
      setStatus("error");
      throw e;
    } finally {
      pending = null;
    }
  })();
  return pending;
}

/** Catalog load state for React; starts loading on first use. */
export function useFirmwareCatalog(): FirmwareCatalogStatus {
  useEffect(() => {
    if (status === "idle") void loadFirmwareCatalog().catch(() => {});
  }, []);
  return useSyncExternalStore(subscribe, () => status);
}

function subscribe(l: () => void): () => void {
  listeners.add(l);
  return () => listeners.delete(l);
}

/** Every hosted firmware, in catalog order (empty until loaded). */
export function firmwareCatalog(): readonly FirmwareEntry[] {
  return entries;
}

/** Hosted firmware of one board revision. */
export function firmwareFor(board: string, revision: string): FirmwareEntry | undefined {
  return entries.find((e) => e.board === board && e.revision === revision);
}

/** Board names with hosted firmware. */
export function firmwareBoards(): string[] {
  return [...new Set(entries.map((e) => e.board))];
}

/** Hosted revisions of a board. */
export function firmwareRevisions(board: string): FirmwareEntry[] {
  return entries.filter((e) => e.board === board);
}

/** Category of boards whose board.json has none. */
export const OTHER_CATEGORY = "Other";

/** A board in the updater's list. */
export interface FirmwareBoard {
  board: string;
  category: string;
  /** Aliases of all its revisions. */
  aliases: string[];
  /** Aliases that match the search (every alias when there is no search). */
  matchedAliases: string[];
}

export interface FirmwareBoardGroup {
  category: string;
  boards: FirmwareBoard[];
}

/** Lower case, letters and digits only: "ESP32-S3" and "esp32s3" compare equal. */
function squash(s: string): string {
  return s.toLowerCase().replace(/[^a-z0-9]/g, "");
}

/** Search words of a query, squashed; empty ones dropped. */
export function searchTokens(query: string): string[] {
  return query.split(/\s+/).map(squash).filter(Boolean);
}

const byName = (a: string, b: string) => a.localeCompare(b, undefined, { numeric: true, sensitivity: "base" });

/**
 * Hosted boards grouped by category (alphabetical, "Other" last; boards
 * alphabetical inside), filtered by `query`: every word must appear in the
 * board name, category, description or one of its aliases.
 */
export function firmwareBoardGroups(query = ""): FirmwareBoardGroup[] {
  const tokens = searchTokens(query);
  const groups = new Map<string, FirmwareBoard[]>();
  for (const board of firmwareBoards()) {
    const revs = firmwareRevisions(board);
    const category = revs.find((e) => e.category)?.category ?? OTHER_CATEGORY;
    const aliases = [...new Set(revs.flatMap((e) => e.aliases ?? []))];
    let matchedAliases = aliases;
    if (tokens.length) {
      const fields = [board, category, ...revs.map((e) => e.description ?? "")].map(squash);
      const sq = aliases.map(squash);
      const hit = (t: string) => fields.some((f) => f.includes(t)) || sq.some((a) => a.includes(t));
      if (!tokens.every(hit)) continue;
      // Aliases with every word, else those with any word the board name / description lacks.
      const all = aliases.filter((_, i) => tokens.every((t) => sq[i].includes(t)));
      const rest = tokens.filter((t) => !fields.some((f) => f.includes(t)));
      matchedAliases = all.length ? all : aliases.filter((_, i) => rest.some((t) => sq[i].includes(t)));
    }
    const list = groups.get(category) ?? [];
    list.push({ board, category, aliases, matchedAliases });
    groups.set(category, list);
  }
  return [...groups.entries()]
    .sort(([a], [b]) => (a === OTHER_CATEGORY ? 1 : b === OTHER_CATEGORY ? -1 : byName(a, b)))
    .map(([category, boards]) => ({ category, boards: boards.sort((a, b) => byName(a.board, b.board)) }));
}
