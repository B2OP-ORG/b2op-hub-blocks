// Version index cache, switching, and the startup "new version" prompt.

import { create } from "zustand";
import {
  APP_VERSION, compareVersions, fetchVersionIndex, offeredUpdate, rememberCurrentIfUnset, skipVersion,
  switchToVersion, versioned, type VersionIndex,
} from "../../version/versions";
import { showChoice, showConfirm } from "../dialog";
import { newerDataVersion } from "../../project/dataVersion";
import { isGuest } from "../../project/backends/guest";
import { startGuestFlow } from "../actions/storage";

/** Last fetched server version index. */
export const useVersions = create<{ index: VersionIndex | null }>(() => ({ index: null }));

export async function refreshIndex(): Promise<VersionIndex | null> {
  const index = await fetchVersionIndex();
  if (index) useVersions.setState({ index });
  return index ?? useVersions.getState().index;
}

/** Open `v`, asking first when it's older than this build (its storage format may be older). */
export async function chooseVersion(v: string) {
  if (v === APP_VERSION) return;
  if (compareVersions(v, APP_VERSION) < 0) {
    const ok = await showConfirm(
      `Switch to older version ${v}?`,
      "Projects and settings in this browser were saved by a newer version, so the older one opens them read-only: "
        + "it doesn't save changes to them (download a project as .zip to keep edits). Folder projects on disk are still saved.",
      { confirmLabel: `Open ${v}` },
    );
    if (!ok) return;
  }
  switchToVersion(v);
}

/**
 * On startup: remember this version if the loader didn't, and offer a newer
 * deployed version (Switch / Stay / Skip it).
 */
export async function checkForNewVersion() {
  if (newerDataVersion && !isGuest()) {
    await readOnlyPrompt(newerDataVersion);
    return;
  }
  if (!versioned()) return;
  rememberCurrentIfUnset();
  const index = await refreshIndex();
  const v = index && offeredUpdate(index);
  if (!v) return;
  const choice = await showChoice(
    "New editor version",
    `Version ${v} is available (you're on ${APP_VERSION}). Your choice is remembered; switch versions any time from the version button above the side panel.`,
    [
      { value: "skip", label: `Skip ${v}` },
      { value: "stay", label: `Stay on ${APP_VERSION}` },
      { value: "switch", label: `Switch to ${v}`, kind: "primary" },
    ],
    "stay",
  );
  if (choice === "switch") switchToVersion(v);
  else if (choice === "skip") skipVersion(v);
}

/** Version to open for data written by `dataVersion`: that one when it's deployed, else the latest if it's at least as new. */
export async function newerVersionFor(dataVersion: string): Promise<string | null> {
  if (!versioned()) return null;
  const index = await refreshIndex();
  if (!index) return null;
  if (index.versions.some((e) => e.version === dataVersion)) return dataVersion;
  return compareVersions(index.latest, dataVersion) >= 0 ? index.latest : null;
}

/**
 * This browser's data was written by a newer version: explain read-only mode
 * and offer that version or a guest session.
 */
export async function readOnlyPrompt(dataVersion: string) {
  const target = await newerVersionFor(dataVersion);
  const choice = await showChoice(
    "Saved by a newer version",
    `This browser's projects and settings were last used by editor version ${dataVersion}; this is ${APP_VERSION}, which may not read them correctly. `
      + "To keep them safe, this version doesn't save any changes to them: edits last until the tab closes (download a project as .zip to keep it).",
    [
      { value: "readonly", label: "Continue read-only" },
      { value: "guest", label: "Start guest session" },
      ...(target ? [{ value: "switch" as const, label: `Switch to ${target}`, kind: "primary" as const }] : []),
    ],
    "readonly",
  );
  if (choice === "switch" && target) switchToVersion(target);
  else if (choice === "guest") await startGuestFlow();
}
