// Device → project: load files and folders from the hub's SD card.

import { fileHash } from "../../project/format";
import { MANIFEST_NAME, entriesToProject, parseManifest } from "../../project/serialize";
import { sha256Hex, storeAssets } from "../../project/assets";
import { devBaseName, devJoin, relJoin } from "../../project/paths";
import { CancelledError, deviceRelPath, projectRoot } from "../../run/deviceSync";
import { type NewProjectTarget, useApp } from "../../state/store";
import { showAlert } from "../dialog";
import { addFilesWithPrompt, fileInputFromBytes } from "./common";
import { pickProject, pickSaveTarget } from "./project";

// ── Device → project ─────────────────────────────────────────────────────────

/** Read a file from a device with progress + cancel through the transfer overlay. */
export async function readDeviceFile(deviceKey: string, path: string): Promise<Uint8Array> {
  const { devices, setTransfer, transferSignal } = useApp.getState();
  const files = devices[deviceKey]?.handle.files;
  if (!files) throw new Error("No hub connected.");
  const label = `Reading ${devBaseName(path)}…`;
  const startedAt = Date.now();
  setTransfer(deviceKey, { label, sent: 0, total: 0, startedAt });
  try {
    // Cancel → ABORT; rejects with CancelledError once the hub confirms.
    return await files.readFileRaw(path, {
      signal: transferSignal(deviceKey),
      onProgress: (sent, total) => {
        useApp.getState().setTransfer(deviceKey, { label, sent, total, startedAt });
      },
    });
  } finally {
    useApp.getState().setTransfer(deviceKey, null);
  }
}

async function reportDeviceError(action: string, e: unknown, deviceKey?: string): Promise<void> {
  const { appendConsole } = useApp.getState();
  if (e instanceof CancelledError || (e as Error)?.message === "Cancelled") {
    // The protocol layer already sent ABORT for the cancelled stream.
    appendConsole("info", `[${action} cancelled]\n`, deviceKey);
    return;
  }
  appendConsole("err", `[${action} failed: ${(e as Error).message}]\n`, deviceKey);
  await showAlert(`Couldn't ${action}`, (e as Error).message);
}

/** Load one SD file into a project (top level). */
export async function loadDeviceFileIntoProject(deviceKey: string, path: string, projectId: string): Promise<void> {
  try {
    const bytes = await readDeviceFile(deviceKey, path);
    const input = await fileInputFromBytes(devBaseName(path), bytes);
    if (!input) {
      await showAlert("Not a text file", `"${devBaseName(path)}" isn't UTF-8 text or an image and can't be used here.`);
      return;
    }
    const ids = await addFilesWithPrompt(projectId, [input]);
    if (!ids) return;
    const s = useApp.getState();
    if (projectId === s.mfp.id && ids[0]) s.openFile(ids[0]);
    s.appendConsole("info", `[load ← ${path} (${bytes.length}B)]\n`, deviceKey);
  } catch (e) {
    await reportDeviceError("load file", e, deviceKey);
  }
}

export async function loadDeviceFileIntoPickedProject(deviceKey: string, path: string): Promise<void> {
  const id = await pickProject(`Load "${devBaseName(path)}" into project`);
  if (id) await loadDeviceFileIntoProject(deviceKey, path, id);
}

/** Recursively read an SD directory into a new project (manifest: modes, folders, roles). Resolves to its id. */
export async function loadDeviceDirAsProject(deviceKey: string, dirPath: string, target?: NewProjectTarget): Promise<string | null> {
  const device = useApp.getState().devices[deviceKey]?.handle.files;
  if (!device) return null;
  const files = new Map<string, Uint8Array>();
  const dirs: string[] = [];
  try {
    const walk = async (abs: string, rel: string): Promise<void> => {
      const entries = await device.ls(abs);
      for (const e of entries) {
        if (useApp.getState().devices[deviceKey]?.transferCancel) throw new CancelledError();
        const childAbs = devJoin(abs, e.name);
        const childRel = relJoin(rel, e.name);
        if (e.isDir) {
          if (e.name === "__pycache__") continue;
          dirs.push(childRel);
          await walk(childAbs, childRel);
        } else {
          files.set(childRel, await readDeviceFile(deviceKey, childAbs));
        }
      }
    };
    await walk(dirPath, "");
  } catch (e) {
    await reportDeviceError("load folder", e, deviceKey);
    return null;
  }

  const { project, skipped, assets } = await entriesToProject(files, devBaseName(dirPath) || "Imported", sha256Hex, { dirs });
  await storeAssets(assets);
  const where = target ?? await pickSaveTarget(`Save "${project.title}" in`);
  if (!where) return null;
  let id: string;
  try {
    id = await useApp.getState().importProject(project, true, where);
  } catch (e) {
    await showAlert("Couldn't save the project", (e as Error).message);
    return null;
  }

  // If the project maps back onto the same SD folder, its files are already in sync.
  const p = useApp.getState().getProject(id);
  if (p && projectRoot(p.title) === dirPath.replace(/\/+$/, "")) {
    const hashes: Record<string, string> = {};
    for (const f of p.files) if (deviceRelPath(f.name) === f.name) hashes[f.name] = fileHash(f);
    useApp.getState().recordUpload(id, deviceKey, hashes, true);
  }
  useApp.getState().persist();
  useApp.getState().openSidebarTab("explorer");
  useApp.getState().appendConsole("info", `[loaded ${dirPath} as project "${project.title}": ${project.files.length} file${project.files.length === 1 ? "" : "s"}]\n`, deviceKey);
  if (skipped.length) await showAlert("Some files were skipped", <>Not text or image files:<ul>{skipped.map((x) => <li key={x}><code>{x}</code></li>)}</ul></>);
  return id;
}

/** Project folders on a device's SD card (folders under /sd holding a b2op-project.json). */
export async function listHubProjects(deviceKey: string): Promise<{ path: string; title: string }[]> {
  const device = useApp.getState().devices[deviceKey]?.handle.files;
  if (!device) return [];
  const out: { path: string; title: string }[] = [];
  for (const e of await device.ls("/sd")) {
    if (!e.isDir) continue;
    const path = devJoin("/sd", e.name);
    const inside = await device.ls(path).catch(() => []);
    if (!inside.some((x) => !x.isDir && x.name === MANIFEST_NAME)) continue;
    let title = e.name;
    try {
      const m = parseManifest(new TextEncoder().encode(await device.readFile(devJoin(path, MANIFEST_NAME))));
      if (m?.title) title = m.title;
    } catch { /* keep the folder name */ }
    out.push({ path, title });
  }
  return out.sort((a, b) => a.title.localeCompare(b.title));
}
