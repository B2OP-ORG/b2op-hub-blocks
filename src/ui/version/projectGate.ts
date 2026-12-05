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
  const open = target ? [{ value: "open" as const, label: `Open in ${target}`, kind: newer ? "primary" as const : "default" as const }] : [];
  const choice = await showChoice<"cancel" | "open" | "migrate">(
    newer ? `"${p.title}" is from a newer editor` : `"${p.title}" is from an older editor`,
    newer
      ? `It was saved by version ${pv}; this is ${APP_VERSION}. This version can't open it without risking what ${majorMinor(pv)} stored in it.`
        + (target ? "" : ` Version ${majorMinor(pv)} isn't available here; open the project there to change it.`)
      : `It was saved by version ${pv}; this is ${APP_VERSION}. Migrate it to open it here: it's then saved as a ${majorMinor(APP_VERSION)} project, `
        + `and ${majorMinor(pv)} won't open it any more. Download it as .zip first to keep an old copy.`
        + (target ? ` Or open it unchanged in ${target}.` : ""),
    [
      { value: "cancel", label: "Cancel" },
      ...open,
      ...(newer ? [] : [{ value: "migrate" as const, label: `Migrate to ${majorMinor(APP_VERSION)}`, kind: "primary" as const }]),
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
