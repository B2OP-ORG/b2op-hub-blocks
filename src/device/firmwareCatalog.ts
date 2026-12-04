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
