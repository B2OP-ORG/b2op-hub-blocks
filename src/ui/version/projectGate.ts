// Opening a project saved by another major.minor editor version: ask whether to
// migrate it (older project), open it in a version that matches it, or cancel.

import { useApp } from "../../state/store";
import { setProjectVersionGate, type VersionGateResult } from "../../state/store/projectsSlice";
import type { MultiFileProject } from "../../project/format";
import { saveProjectIndex } from "../../project/storage";
import { flushSaves } from "../../project/backends/repo";
import { APP_VERSION, majorMinor, nearestDeployed, projectCompat, switchToVersion, versioned } from "../../version/versions";
import { showChoice } from "../dialog";
import { refreshIndex } from "./versionActions";
import { t } from "../../i18n";

/** Deployed version to open a project of version `v` in (same major.minor), or null. */
async function versionFor(v: string): Promise<string | null> {
  // A guest session's projects live in this tab only: they can't follow to another version.
  if (!versioned() || useApp.getState().guest) return null;
  const index = await refreshIndex();
  return index ? nearestDeployed(index, v) : null;
}

/** Reload into editor version `v` with project `id` open. */
async function openInVersion(id: string, v: string) {
  const st = useApp.getState();
  st.persist();
  await flushSaves().catch(() => {});
  st.freezeStorage(); // nothing may overwrite the active project id below
  saveProjectIndex(st.projects, id);
  switchToVersion(v);
}

async function gate(p: MultiFileProject): Promise<VersionGateResult> {
  const pv = p.version!;
  const newer = projectCompat(pv) === "newer";
  const target = await versionFor(pv);
  const open = target ? [{ value: "open" as const, label: t("version.openIn", { version: target }), kind: newer ? "primary" as const : "default" as const }] : [];
  const choice = await showChoice<"cancel" | "open" | "migrate">(
    newer ? t("version.newerTitle", { title: p.title }) : t("version.olderTitle", { title: p.title }),
    newer
      ? t("version.newerBody", { saved: pv, current: APP_VERSION, savedMinor: majorMinor(pv) })
        + (target ? "" : " " + t("version.notAvailable", { savedMinor: majorMinor(pv) }))
      : t("version.olderBody", { saved: pv, current: APP_VERSION, savedMinor: majorMinor(pv), currentMinor: majorMinor(APP_VERSION) })
        + (target ? " " + t("version.orOpenIn", { version: target }) : ""),
    [
      { value: "cancel", label: t("common.cancel") },
      ...open,
      ...(newer ? [] : [{ value: "migrate" as const, label: t("version.migrateTo", { version: majorMinor(APP_VERSION) }), kind: "primary" as const }]),
    ],
    "cancel",
  );
  if (choice === "open" && target) {
    await openInVersion(p.id, target);
    return "cancel";
  }
  return choice === "migrate" && !newer ? "migrate" : "cancel";
}

export function installProjectVersionGate() {
  setProjectVersionGate(gate);
}
