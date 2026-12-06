// Where projects live: folders on disk, copies, the hub's SD card, guest
// sessions and clearing this browser's data.

import { useApp, deviceLabel, pickedFolderKind, sessionList } from "../../state/store";
import { deleteHandleDb } from "../../project/backends/handles";
import { writeProjectDir, forgetDiskState } from "../../project/backends/folder";
import { flushSaves } from "../../project/backends/repo";
import { setGuest } from "../../project/backends/guest";
import { deleteAssetDb } from "../../project/assets";
import { disconnectAll } from "../../run/connections";
import { newId } from "../../utils/id";
import { showAlert, showChoice, showConfirm, showList } from "../dialog";
import { downloadProjectZip, pickSaveTarget } from "./project";
import { listHubProjects, loadDeviceDirAsProject } from "./device";
import { Trans } from "react-i18next";
import { t } from "../../i18n";


async function pickDirectory(id: string): Promise<FileSystemDirectoryHandle | null> {
  if (!window.showDirectoryPicker) {
    await showAlert(t("storage.notSupported"), t("projects.noFolderAccess"));
    return null;
  }
  try {
    return await window.showDirectoryPicker({ id, mode: "readwrite" });
  } catch (e) {
    if ((e as Error).name === "AbortError") return null;
    await showAlert(t("storage.openFolderFailed"), (e as Error).message);
    return null;
  }
}

/** Open a workspace: a folder whose subfolders are projects. */
export async function openWorkspaceFlow(): Promise<void> {
  const h = await pickDirectory("b2op-workspace");
  if (!h) return;
  if ((await pickedFolderKind(h)) === "project") {
    const c = await showChoice(t("storage.isProjectTitle", { name: h.name }), t("storage.isProjectBody"), [
      { value: "cancel", label: t("common.cancel") },
      { value: "workspace", label: t("storage.openAsWorkspace") },
      { value: "project", label: t("storage.openAsProject"), kind: "primary" },
    ], "cancel");
    if (c === "cancel") return;
    if (c === "project") { await openProjectFolder(h); return; }
  }
  await useApp.getState().addRoot(h, "workspace");
  useApp.getState().openSidebarTab("projects");
}

/** Open one project folder (an empty folder becomes a new project). */
export async function openFolderFlow(): Promise<void> {
  const h = await pickDirectory("b2op-project");
  if (!h) return;
  if ((await pickedFolderKind(h)) === "workspace") {
    const c = await showChoice(t("storage.isWorkspaceTitle", { name: h.name }), t("storage.isWorkspaceBody"), [
      { value: "cancel", label: t("common.cancel") },
      { value: "project", label: t("storage.openAsOneProject") },
      { value: "workspace", label: t("storage.openAsWorkspace"), kind: "primary" },
    ], "cancel");
    if (c === "cancel") return;
    if (c === "workspace") {
      await useApp.getState().addRoot(h, "workspace");
      useApp.getState().openSidebarTab("projects");
      return;
    }
  }
  await openProjectFolder(h);
}

async function openProjectFolder(h: FileSystemDirectoryHandle): Promise<void> {
  const st = useApp.getState();
  const rootId = await st.addRoot(h, "folder");
  const meta = useApp.getState().projects.find((m) => m.source?.kind === "folder" && m.source.rootId === rootId);
  if (!meta) {
    const err = useApp.getState().folderRoots.find((r) => r.id === rootId)?.error;
    if (err) await showAlert(t("storage.openFolderFailed"), err);
    return;
  }
  try {
    await useApp.getState().switchProject(meta.id);
    useApp.getState().openSidebarTab("explorer");
  } catch (e) {
    await showAlert(t("projects.openFailed"), (e as Error).message);
  }
}

/** Save a copy of a project into a folder the user picks, and open that copy. */
export async function saveToFolderFlow(projectId: string): Promise<void> {
  const st = useApp.getState();
  const p = await st.loadAnyProject(projectId).catch(() => null);
  if (!p) return;
  const h = await pickDirectory("b2op-project");
  if (!h) return;
  const kind = await pickedFolderKind(h);
  if (kind !== "empty") {
    const ok = await showConfirm(t("storage.writeIntoTitle", { name: h.name }), kind === "project"
      ? t("storage.writeIntoProject")
      : t("storage.writeIntoNonEmpty"), { confirmLabel: t("storage.write"), danger: kind === "project" });
    if (!ok) return;
  }
  const copy = { ...p, id: newId(), title: st.uniqueProjectTitle(p.title) };
  try {
    const tmp = "copy:" + copy.id;
    await writeProjectDir(h, tmp, copy);
    forgetDiskState(tmp);
  } catch (e) {
    await showAlert(t("storage.writeFailed"), (e as Error).message);
    return;
  }
  await openProjectFolder(h);
}

/** Copy a project into this browser (or the guest session). */
export async function copyToBrowserFlow(projectId: string): Promise<void> {
  const p = await useApp.getState().loadAnyProject(projectId).catch(() => null);
  if (p) await useApp.getState().importProject({ ...p, title: p.title }, false, { kind: "local" });
}

/**
 * Move a project into a workspace folder (or copy it: `copy`). Moving keeps
 * the project's upload records and roles; the original is removed after the
 * workspace copy is written (a project folder opened on its own only leaves the list).
 */
export async function moveToWorkspaceFlow(projectId: string, rootId: string, copy = false): Promise<void> {
  const st = useApp.getState();
  const title = st.projects.find((m) => m.id === projectId)?.title ?? t("storage.projectFallback");
  const ws = st.folderRoots.find((r) => r.id === rootId)?.name ?? t("projects.workspace");
  const fromFolder = st.sourceOf(projectId).kind === "folder";
  if (st.projectOps[projectId]) return; // already on its way
  st.setProjectOp(projectId, { kind: copy ? "copy" : "move", rootId });
  try {
    const id = await st.moveProjectTo(projectId, { kind: "workspace", rootId }, copy);
    if (!id) return;
    useApp.getState().appendConsole("info", `[${t(copy ? "storage.log.copied" : !fromFolder ? "storage.log.moved" : "storage.log.movedKeepFolder", { title, workspace: ws })}]\n`);
  } catch (e) {
    useApp.getState().setProjectOp(projectId, null);
    await showAlert(copy ? t("storage.copyFailed") : t("storage.moveFailed"), (e as Error).message);
  } finally {
    useApp.getState().setProjectOp(projectId, null);
  }
}

/** Load a project from a hub (folders the editor uploaded with their manifest; / on boards without an SD card). */
export async function openFromHubFlow(): Promise<void> {
  const st = useApp.getState();
  const hubs = sessionList(st).filter((d) => d.handle.files);
  if (hubs.length === 0) {
    await showAlert(t("storage.noHubTitle"), t("storage.noHubBody"));
    return;
  }
  const key = hubs.length === 1 ? hubs[0].key : await showList(t("storage.pickHub"), hubs.map((d) => ({ value: d.key, label: deviceLabel(st, d.key), current: d.key === st.activeDeviceKey })));
  if (!key) return;
  let found: { path: string; title: string }[];
  try {
    found = await listHubProjects(key);
  } catch (e) {
    await showAlert(t("storage.readHubFailed"), (e as Error).message);
    return;
  }
  if (found.length === 0) {
    await showAlert(t("storage.noProjectsTitle"), t("storage.noProjectsBody"));
    return;
  }
  const path = await showList(t("storage.projectsOn", { device: deviceLabel(useApp.getState(), key) }), found.map((f) => ({ value: f.path, label: f.title, detail: f.path })));
  if (!path) return;
  const where = await pickSaveTarget(t("storage.saveCopyIn"));
  if (where) await loadDeviceDirAsProject(key, path, where);
}

/** Start a guest session: nothing is stored in this browser until the tab closes. */
export async function startGuestFlow(): Promise<void> {
  const ok = await showConfirm(t("storage.guestStartTitle"), t("storage.guestStartBody"), { confirmLabel: t("storage.guestStartConfirm") });
  if (!ok) return;
  useApp.getState().persist();
  await flushSaves().catch(() => {});
  useApp.getState().freezeStorage();
  setGuest(true);
  location.reload();
}

/** End the guest session (optionally downloading its projects first). */
export async function endGuestFlow(): Promise<void> {
  const projects = useApp.getState().projects.filter((m) => m.source?.kind === "memory");
  const c = await showChoice(t("storage.guestEndTitle"), t("storage.guestEndBody", { count: projects.length }), [
    { value: "cancel", label: t("common.cancel") },
    { value: "discard", label: t("storage.guestEndDiscard"), kind: "danger" },
    { value: "download", label: t("storage.guestEndDownload"), kind: "primary" },
  ], "cancel");
  if (c === "cancel") return;
  if (c === "download") {
    useApp.getState().persist();
    for (const m of projects) await downloadProjectZip(m.id);
  }
  useApp.getState().freezeStorage();
  setGuest(false);
  location.reload();
}

/** Remove everything this app stored in the browser (projects, images, settings, remembered folders and hubs). */
export async function clearDataFlow(): Promise<void> {
  const ok = await showConfirm(t("storage.clearTitle"), <Trans i18nKey="storage.clearBody" />, { confirmLabel: t("storage.clearConfirm"), danger: true });
  if (!ok) return;
  await disconnectAll().catch(() => {});
  await flushSaves().catch(() => {});
  useApp.getState().freezeStorage();
  try {
    for (const k of Object.keys(localStorage)) if (k.startsWith("b2op.")) localStorage.removeItem(k);
    for (const k of Object.keys(sessionStorage)) if (k.startsWith("b2op.")) sessionStorage.removeItem(k);
  } catch { /* storage blocked */ }
  await Promise.all([deleteAssetDb(), deleteHandleDb()]);
  location.reload();
}

