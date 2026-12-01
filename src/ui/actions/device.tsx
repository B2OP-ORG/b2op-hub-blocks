// Device → project: load files and folders from the hub's SD card.

import { fileHash, newMultiFileProject } from "../../project/format";
import { devBaseName, devJoin, relJoin } from "../../project/paths";
import { CancelledError, deviceRelPath, projectRoot } from "../../run/deviceSync";
import { type NewFileInput, useApp } from "../../state/store";
import { showAlert } from "../dialog";
import { addFilesWithPrompt, fileInputFromBytes } from "./common";
import { pickProject } from "./project";
import { newId } from "../../utils/id";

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

/** Recursively read an SD directory into a new project. */
export async function loadDeviceDirAsProject(deviceKey: string, dirPath: string): Promise<void> {
  const device = useApp.getState().devices[deviceKey]?.handle.files;
  if (!device) return;
  const files: NewFileInput[] = [];
  const folders: string[] = [];
  const skipped: string[] = [];
  try {
    const walk = async (abs: string, rel: string): Promise<void> => {
      const entries = await device.ls(abs);
      for (const e of entries) {
        if (useApp.getState().devices[deviceKey]?.transferCancel) throw new CancelledError();
        const childAbs = devJoin(abs, e.name);
        const childRel = relJoin(rel, e.name);
        if (e.isDir) {
          folders.push(childRel);
          await walk(childAbs, childRel);
        } else {
          const bytes = await readDeviceFile(deviceKey, childAbs);
          const input = await fileInputFromBytes(childRel, bytes);
          if (!input) skipped.push(childRel);
          else files.push(input);
        }
      }
    };
    await walk(dirPath, "");
  } catch (e) {
    await reportDeviceError("load folder", e, deviceKey);
    return;
  }

  const s = useApp.getState();
  const title = s.uniqueProjectTitle(devBaseName(dirPath) || "Imported");
  const base = newMultiFileProject(title);
  const withIds = files.map((f) => ({ id: newId(), name: f.name, content: f.content, mode: f.mode, ...(f.asset ? { asset: f.asset } : {}) }));
  const first = withIds.find((f) => f.name === "main.py") ?? withIds[0];
  const id = s.importProject({
    ...base,
    files: withIds,
    folders,
    openFileIds: first ? [first.id] : [],
    activeFileId: first?.id ?? "",
  }, true);

  // If the project maps back onto the same SD folder, its files are already in sync.
  const p = useApp.getState().getProject(id);
  if (p && projectRoot(p.title) === dirPath.replace(/\/+$/, "")) {
    const hashes: Record<string, string> = {};
    for (const f of p.files) if (deviceRelPath(f.name) === f.name) hashes[f.name] = fileHash(f);
    useApp.getState().recordUpload(id, deviceKey, hashes, true);
  }
  useApp.getState().persist();
  useApp.getState().openSidebarTab("explorer");
  useApp.getState().appendConsole("info", `[loaded ${dirPath} as project "${title}": ${files.length} file${files.length === 1 ? "" : "s"}]\n`, deviceKey);
  if (skipped.length) await showAlert("Some files were skipped", <>Not text or image files:<ul>{skipped.map((x) => <li key={x}><code>{x}</code></li>)}</ul></>);
}
