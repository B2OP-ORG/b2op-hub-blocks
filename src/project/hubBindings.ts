// Project-side helpers for hub bindings (which hub runs which file).

import type { HubBinding, MultiFileProject, ProjectFile, ProjectSettings, UnassignedEntry } from "./format";

/** Chip id of a device key (`chip:<id>`, see device/drivers/identity.ts); null for keys without one. */
export function chipIdOfKey(deviceKey: string): string | null {
  return deviceKey.startsWith("chip:") ? deviceKey.slice(5) : null;
}

/** Device key of a chip id. */
export const keyOfChip = (chipId: string) => `chip:${chipId}`;

/** The binding of a hub in `p`, if any. */
export function bindingOf(p: Pick<MultiFileProject, "hubs">, chipId: string | null): HubBinding | undefined {
  return chipId ? p.hubs.find((h) => h.chipId === chipId) : undefined;
}

/** Hubs with `chipId` bound to `entry` (null: unbound). Keeps order; a new binding goes last. */
export function withBinding(hubs: HubBinding[], chipId: string, entry: string | null, name?: string): HubBinding[] {
  const i = hubs.findIndex((h) => h.chipId === chipId);
  if (entry === null) return i < 0 ? hubs : hubs.filter((_, j) => j !== i);
  const next: HubBinding = { chipId, entry, ...(name ? { name } : i >= 0 && hubs[i].name ? { name: hubs[i].name } : {}) };
  return i < 0 ? [...hubs, next] : hubs.map((h, j) => (j === i ? next : h));
}

const isRemote = (f: ProjectFile) => !f.asset && f.name.toLowerCase().endsWith(".remote");

/** A layout's `files` with paths moved; the same string when nothing moved / not a layout. */
function moveLayoutFiles(content: string, move: (path: string) => string): string {
  let raw: unknown;
  try { raw = JSON.parse(content); } catch { return content; }
  const l = raw as { files?: unknown } | null;
  if (!l || typeof l !== "object" || !Array.isArray(l.files)) return content;
  let changed = false;
  const files = l.files.map((x) => {
    if (typeof x !== "string") return x;
    const y = move(x);
    if (y !== x) changed = true;
    return y;
  });
  return changed ? JSON.stringify({ ...l, files }, null, 2) + "\n" : content;
}

/**
 * Bindings, per-file boards and controller layouts follow their files when
 * they are renamed / moved. `files` are the project files after the move.
 */
export function retargetEntries(p: MultiFileProject, files: ProjectFile[], move: (path: string) => string):
  { files: ProjectFile[]; hubs: HubBinding[]; unassigned?: UnassignedEntry[]; settings: ProjectSettings } {
  const hubs = p.hubs.some((h) => move(h.entry) !== h.entry) ? p.hubs.map((h) => ({ ...h, entry: move(h.entry) })) : p.hubs;
  const unassigned = p.unassigned?.some((u) => move(u.entry) !== u.entry) ? p.unassigned.map((u) => ({ ...u, entry: move(u.entry) })) : p.unassigned;
  let settings = p.settings;
  const fb = p.settings.fileBoards;
  if (fb && Object.keys(fb).some((k) => move(k) !== k)) {
    settings = { ...p.settings, fileBoards: Object.fromEntries(Object.entries(fb).map(([k, v]) => [move(k), v])) };
  }
  const out = files.map((f) => {
    if (!isRemote(f)) return f;
    const content = moveLayoutFiles(f.content, move);
    return content === f.content ? f : { ...f, content };
  });
  return { files: out, hubs, ...(unassigned ? { unassigned } : {}), settings };
}

/** Board override of a file, if any. */
export function fileBoardOf(p: Pick<MultiFileProject, "settings">, entry: string): string | undefined {
  return p.settings.fileBoards?.[entry];
}
