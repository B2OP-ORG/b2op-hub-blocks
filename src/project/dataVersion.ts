// Version of the browser-stored data (projects, their images, settings): the
// highest editor version that has run against it. A build older than that may
// not understand what a newer one wrote, so it opens the data read-only: reads
// come from storage, writes stay in memory for this tab (see storage.ts and
// assets.ts). Folder projects on disk aren't covered.

import { APP_VERSION, compareVersions } from "../version/versions";
import { isGuest } from "./backends/guest";

export const DATA_VERSION_KEY = "b2op.dataVersion";

/** The stored data version when it's newer than this build, else null (and the marker is raised to this build). */
export function checkDataVersion(current = APP_VERSION, guest = isGuest()): string | null {
  let stored: string | null = null;
  try { stored = localStorage.getItem(DATA_VERSION_KEY); } catch { return null; }
  if (stored && compareVersions(stored, current) > 0) return stored;
  // A guest session doesn't touch the stored data, so it doesn't claim it either.
  if (!guest && stored !== current) {
    try { localStorage.setItem(DATA_VERSION_KEY, current); } catch { /* storage blocked */ }
  }
  return null;
}

/** Newer version that wrote this browser's data (this build then doesn't save it), or null. Decided once at load. */
export const newerDataVersion: string | null = checkDataVersion();

/** Whether browser storage is read-only for this build (writes are kept in memory only). */
export const storageReadOnly = (): boolean => newerDataVersion !== null;
