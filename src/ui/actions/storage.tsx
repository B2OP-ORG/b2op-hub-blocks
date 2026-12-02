// Where projects live: folders on disk, copies, the hub's SD card, guest
// sessions and clearing this browser's data.

import { useApp, deviceLabel, pickedFolderKind, sessionList } from "../../state/store";
import { NO_FS, deleteHandleDb } from "../../project/backends/handles";
import { writeProjectDir, forgetDiskState } from "../../project/backends/folder";
import { flushSaves } from "../../project/backends/repo";
import { setGuest } from "../../project/backends/guest";
import { deleteAssetDb } from "../../project/assets";
import { disconnectAll } from "../../run/connections";
import { newId } from "../../utils/id";
import { showAlert, showChoice, showConfirm, showList } from "../dialog";
import { downloadProjectZip, pickSaveTarget } from "./project";
import { listHubProjects, loadDeviceDirAsProject } from "./device";


async function pickDirectory(id: string): Promise<FileSystemDirectoryHandle | null> {
  if (!window.showDirectoryPicker) {
    await showAlert("Not supported", NO_FS);
    return null;
  }
  try {
    return await window.showDirectoryPicker({ id, mode: "readwrite" });
  } catch (e) {
    if ((e as Error).name === "AbortError") return null;
    await showAlert("Couldn't open the folder", (e as Error).message);
    return null;
  }
}

/** Open a workspace: a folder whose subfolders are projects. */
export async function openWorkspaceFlow(): Promise<void> {
  const h = await pickDirectory("b2op-workspace");
  if (!h) return;
  if ((await pickedFolderKind(h)) === "project") {
    const c = await showChoice(`"${h.name}" is a project`, "It has project files at its top level, so it looks like one project rather than a folder of projects.", [
      { value: "cancel", label: "Cancel" },
      { value: "workspace", label: "Open as workspace" },
      { value: "project", label: "Open as project", kind: "primary" },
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
    const c = await showChoice(`"${h.name}" holds projects`, "Its subfolders are projects, so it looks like a workspace (a folder of projects).", [
      { value: "cancel", label: "Cancel" },
      { value: "project", label: "Open as one project" },
      { value: "workspace", label: "Open as workspace", kind: "primary" },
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
    if (err) await showAlert("Couldn't open the folder", err);
    return;
  }
  try {
    await useApp.getState().switchProject(meta.id);
    useApp.getState().openSidebarTab("explorer");
  } catch (e) {
    await showAlert("Couldn't open the project", (e as Error).message);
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
    const ok = await showConfirm(`Write into "${h.name}"?`, kind === "project"
      ? "This folder already holds a project. Files with the same names are replaced."
      : "This folder isn't empty. The project's files are added to it.", { confirmLabel: "Write", danger: kind === "project" });
    if (!ok) return;
  }
  const copy = { ...p, id: newId(), title: st.uniqueProjectTitle(p.title) };
  try {
    const tmp = "copy:" + copy.id;
    await writeProjectDir(h, tmp, copy);
    forgetDiskState(tmp);
  } catch (e) {
    await showAlert("Couldn't write the folder", (e as Error).message);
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
  const title = st.projects.find((m) => m.id === projectId)?.title ?? "project";
  const ws = st.folderRoots.find((r) => r.id === rootId)?.name ?? "workspace";
  const fromFolder = st.sourceOf(projectId).kind === "folder";
  if (st.projectOps[projectId]) return; // already on its way
  st.setProjectOp(projectId, { kind: copy ? "copy" : "move", rootId });
  try {
    const id = await st.moveProjectTo(projectId, { kind: "workspace", rootId }, copy);
    if (!id) return;
    useApp.getState().appendConsole("info", `[${copy ? "copied" : "moved"} "${title}" to workspace ${ws}${!copy && fromFolder ? " (its old folder stays on disk)" : ""}]\n`);
  } catch (e) {
    useApp.getState().setProjectOp(projectId, null);
    await showAlert(copy ? "Couldn't copy the project" : "Couldn't move the project", (e as Error).message);
  } finally {
    useApp.getState().setProjectOp(projectId, null);
  }
}

/** Load a project from a hub (folders the editor uploaded with their manifest; / on boards without an SD card). */
export async function openFromHubFlow(): Promise<void> {
  const st = useApp.getState();
  const hubs = sessionList(st).filter((d) => d.handle.files);
  if (hubs.length === 0) {
    await showAlert("No hub connected", "Connect a hub in the Devices tab first.");
    return;
  }
  const key = hubs.length === 1 ? hubs[0].key : await showList("Open a project from which hub?", hubs.map((d) => ({ value: d.key, label: deviceLabel(st, d.key), current: d.key === st.activeDeviceKey })));
  if (!key) return;
  let found: { path: string; title: string }[];
  try {
    found = await listHubProjects(key);
  } catch (e) {
    await showAlert("Couldn't read the hub's files", (e as Error).message);
    return;
  }
  if (found.length === 0) {
    await showAlert("No projects found", "The hub has no projects uploaded by the editor. To load any folder, use the Inspector's Files section (right-click → Load as project).");
    return;
  }
  const path = await showList(`Projects on ${deviceLabel(useApp.getState(), key)}`, found.map((f) => ({ value: f.path, label: f.title, detail: f.path })));
  if (!path) return;
  const where = await pickSaveTarget("Save the copy in");
  if (where) await loadDeviceDirAsProject(key, path, where);
}

/** Start a guest session: nothing is stored in this browser until the tab closes. */
export async function startGuestFlow(): Promise<void> {
  const ok = await showConfirm("Start a guest session?", <>
    Projects you make are kept in memory only and are gone when you close the tab (download them as .zip to keep them).
    This browser's projects and folders are hidden until the session ends. The page reloads; connected hubs disconnect.
  </>, { confirmLabel: "Start guest session" });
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
  const c = await showChoice("End the guest session?", `Its ${projects.length} project${projects.length === 1 ? "" : "s"} will be gone. The page reloads.`, [
    { value: "cancel", label: "Cancel" },
    { value: "discard", label: "End without saving", kind: "danger" },
    { value: "download", label: "Download as .zip and end", kind: "primary" },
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
  const ok = await showConfirm("Clear all data in this browser?", <>
    This deletes <b>every project stored in this browser</b>, their images, your settings, the remembered folders and hubs,
    and upload records. Project folders on disk and files on hubs are not touched. The page reloads. This can't be undone.
  </>, { confirmLabel: "Clear everything", danger: true });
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

