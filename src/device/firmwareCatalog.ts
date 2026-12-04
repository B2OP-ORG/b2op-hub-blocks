// Firmware the editor hosts for its updater (public/firmware, added with
// `npm run host-firmware`), keyed by the board name / revision a device
// reports in HELLO.

import boardVersions from "./boardVersions.json";

export interface FirmwareEntry {
  /** HELLO board name ("B2OP Hub"). */
  board: string;
  /** HELLO board revision ("v1.1.0"). */
  revision: string;
  latestFwVersion: string;
  /** esp-web-tools manifest URL. */
  manifestFile: string;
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

type RawEntry = Omit<FirmwareEntry, "board" | "revision">;

/** Every hosted firmware, in boardVersions.json order. */
export const FIRMWARE_CATALOG: readonly FirmwareEntry[] = Object.entries(boardVersions as Record<string, Record<string, RawEntry>>)
  .flatMap(([board, revs]) => Object.entries(revs).map(([revision, e]) => ({ ...e, board, revision })));

/** Hosted firmware of one board revision. */
export function firmwareFor(board: string, revision: string): FirmwareEntry | undefined {
  return FIRMWARE_CATALOG.find((e) => e.board === board && e.revision === revision);
}

/** Board names with hosted firmware. */
export function firmwareBoards(): string[] {
  return [...new Set(FIRMWARE_CATALOG.map((e) => e.board))];
}

/** Hosted revisions of a board. */
export function firmwareRevisions(board: string): FirmwareEntry[] {
  return FIRMWARE_CATALOG.filter((e) => e.board === board);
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
