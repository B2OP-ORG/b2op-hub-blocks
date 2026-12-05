// Version index cache, switching, and the startup "new version" prompt.

import { create } from "zustand";
import {
  APP_VERSION, compareVersions, fetchVersionIndex, majorMinor, offeredUpdate, rememberCurrentIfUnset, skipVersion,
  switchToVersion, versioned, type VersionIndex,
} from "../../version/versions";
import { showChoice, showConfirm } from "../dialog";
import { t } from "../../i18n";

/** Last fetched server version index. */
export const useVersions = create<{ index: VersionIndex | null }>(() => ({ index: null }));

export async function refreshIndex(): Promise<VersionIndex | null> {
  const index = await fetchVersionIndex();
  if (index) useVersions.setState({ index });
  return index ?? useVersions.getState().index;
}

/** Open `v`, first explaining what happens to projects when it's an older major.minor. */
export async function chooseVersion(v: string) {
  if (v === APP_VERSION) return;
  if (compareVersions(majorMinor(v), majorMinor(APP_VERSION)) < 0) {
    const ok = await showConfirm(
      t("version.olderSwitchTitle", { version: v }),
      t("version.olderSwitchBody", { version: v, currentMinor: majorMinor(APP_VERSION), targetMinor: majorMinor(v) }),
      { confirmLabel: t("version.open", { version: v }) },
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
  if (!versioned()) return;
  rememberCurrentIfUnset();
  const index = await refreshIndex();
  const v = index && offeredUpdate(index);
  if (!v) return;
  const choice = await showChoice(
    t("version.newTitle"),
    t("version.newBody", { version: v, current: APP_VERSION }),
    [
      { value: "skip", label: t("version.skip", { version: v }) },
      { value: "stay", label: t("version.stay", { version: APP_VERSION }) },
      { value: "switch", label: t("version.switchTo", { version: v }), kind: "primary" },
    ],
    "stay",
  );
  if (choice === "switch") switchToVersion(v);
  else if (choice === "skip") skipVersion(v);
}
