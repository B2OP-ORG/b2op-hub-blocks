// Device → project: load files and folders from the hub's SD card (or flash
// root on boards without one).

import { fileHash, hashContent } from "../../project/format";
import { MANIFEST_NAME, entriesToProject, parseManifest } from "../../project/serialize";
import { sha256Hex, storeAssets } from "../../project/assets";
import { devBaseName, devJoin, relJoin } from "../../project/paths";
import { holdsFirmwareFiles, isFirmwareFile } from "../../device/firmwareFs";
import {
  CancelledError, deviceRelPath, isSingleProjectDevice, projectRootOn, type RootReplaceInfo,
} from "../../run/deviceSync";
import { type NewProjectTarget, useApp } from "../../state/store";
import { showAlert, showConfirm } from "../dialog";
import { addFilesWithPrompt, fileInputFromBytes } from "./common";
import { pickProject, pickSaveTarget } from "./project";
import { Trans } from "react-i18next";
import { t } from "../../i18n";

// ── Device → project ─────────────────────────────────────────────────────────

/** Ask before an upload replaces what a single-project device (no SD card) holds. */
export function confirmReplaceRoot(info: RootReplaceInfo): Promise<boolean> {
  const shown = info.entries.slice(0, 12);
  return showConfirm(t("deviceFiles.replaceTitle", { device: info.device }), <>
    <p style={{ marginTop: 0 }}>
      {info.existing
        ? <Trans i18nKey="deviceFiles.replaceHoldsProject" values={{ project: info.existing }} />
        : t("deviceFiles.replaceHoldsOther", { project: info.project })}
    </p>
    <ul style={{ margin: "4px 0" }}>
      {shown.map((e) => <li key={e}><code>/{e}</code></li>)}
      {info.entries.length > shown.length && <li>{t("deviceFiles.andMore", { count: info.entries.length - shown.length })}</li>}
    </ul>
    <p style={{ marginBottom: 0 }}>{t("deviceFiles.replaceWarning", { project: info.project })}</p>
  </>, { confirmLabel: t("deviceFiles.deleteAndUpload"), danger: true });
}

/** Read a file from a device with progress + cancel through the transfer overlay. */
export async function readDeviceFile(deviceKey: string, path: string): Promise<Uint8Array> {
  const { devices, setTransfer, transferSignal } = useApp.getState();
  const files = devices[deviceKey]?.handle.files;
  if (!files) throw new Error(t("storage.noHubTitle") + ".");
  const label = t("deviceFiles.reading", { name: devBaseName(path) });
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

async function reportDeviceError(action: "loadFile" | "loadFolder", e: unknown, deviceKey?: string): Promise<void> {
  const { appendConsole } = useApp.getState();
  if (e instanceof CancelledError || (e as Error)?.message === "Cancelled") {
    // The protocol layer already sent ABORT for the cancelled stream.
    appendConsole("info", `[${t("deviceFiles.log.cancelled", { op: t(`deviceFiles.ops.${action}`) })}]\n`, deviceKey);
    return;
  }
  appendConsole("err", `[${t("deviceFiles.log.failed", { op: t(`deviceFiles.ops.${action}`), error: (e as Error).message })}]\n`, deviceKey);
  await showAlert(t(`deviceFiles.failed.${action}`), (e as Error).message);
}

/** Load one SD file into a project (top level). */
export async function loadDeviceFileIntoProject(deviceKey: string, path: string, projectId: string): Promise<void> {
  try {
    const bytes = await readDeviceFile(deviceKey, path);
    const input = await fileInputFromBytes(devBaseName(path), bytes);
    if (!input) {
      await showAlert(t("deviceFiles.notTextTitle"), t("deviceFiles.notTextBody", { name: devBaseName(path) }));
      return;
    }
    const ids = await addFilesWithPrompt(projectId, [input]);
    if (!ids) return;
    const s = useApp.getState();
    if (projectId === s.mfp.id && ids[0]) s.openFile(ids[0]);
    s.appendConsole("info", `[${t("runs.log.loadFile", { path, bytes: bytes.length })}]\n`, deviceKey);
  } catch (e) {
    await reportDeviceError("loadFile", e, deviceKey);
  }
}

export async function loadDeviceFileIntoPickedProject(deviceKey: string, path: string): Promise<void> {
  const id = await pickProject(t("deviceFiles.loadIntoTitle", { name: devBaseName(path) }));
  if (id) await loadDeviceFileIntoProject(deviceKey, path, id);
}

/** Recursively read a device directory into a new project (manifest: modes, folders, roles). Resolves to its id. */
export async function loadDeviceDirAsProject(deviceKey: string, dirPath: string, target?: NewProjectTarget): Promise<string | null> {
  const device = useApp.getState().devices[deviceKey]?.handle.files;
  if (!device) return null;
  const files = new Map<string, Uint8Array>();
  const dirs: string[] = [];
  const dir = dirPath.replace(/\/+$/, "") || "/";
  // The root of a single-project device also holds the firmware's own files:
  // leave them (and folders holding only them) out.
  const skipFirmware = dir === "/" && isSingleProjectDevice(deviceKey);
  try {
    const walk = async (abs: string, rel: string): Promise<void> => {
      const entries = await device.ls(abs);
      for (const e of entries) {
        if (useApp.getState().devices[deviceKey]?.transferCancel) throw new CancelledError();
        const childAbs = devJoin(abs, e.name);
        const childRel = relJoin(rel, e.name);
        if (skipFirmware && !e.isDir && isFirmwareFile(childAbs)) continue;
        if (e.isDir) {
          if (e.name === "__pycache__") continue;
          const firmwareDir = skipFirmware && holdsFirmwareFiles(childAbs);
          const before = files.size + dirs.length;
          const at = dirs.length;
          dirs.push(childRel);
          await walk(childAbs, childRel);
          // A firmware folder with nothing of the project's in it isn't the project's.
          if (firmwareDir && files.size + dirs.length === before + 1) dirs.splice(at, 1);
        } else {
          files.set(childRel, await readDeviceFile(deviceKey, childAbs));
        }
      }
    };
    await walk(dirPath, "");
  } catch (e) {
    await reportDeviceError("loadFolder", e, deviceKey);
    return null;
  }

  const manifestBytes = files.get(MANIFEST_NAME);
  const { project, skipped, assets } = await entriesToProject(files, devBaseName(dirPath) || t("projects.importedName"), sha256Hex, { dirs });
  await storeAssets(assets);
  const where = target ?? await pickSaveTarget(t("projects.saveIn", { title: project.title }));
  if (!where) return null;
  let id: string;
  try {
    id = await useApp.getState().importProject(project, true, where);
  } catch (e) {
    await showAlert(t("deviceFiles.saveProjectFailed"), (e as Error).message);
    return null;
  }

  // If the project maps back onto the same device folder, its files are already
  // in sync. The manifest's hash marks the folder as this copy's (the copy gets
  // a new id), so a single-project device doesn't ask to replace it.
  const p = useApp.getState().getProject(id);
  if (p && projectRootOn(deviceKey, p.title) === dir) {
    const hashes: Record<string, string> = {};
    for (const f of p.files) if (deviceRelPath(f.name) === f.name) hashes[f.name] = fileHash(f);
    if (manifestBytes) hashes[MANIFEST_NAME] = hashContent(new TextDecoder().decode(manifestBytes));
    useApp.getState().recordUpload(id, deviceKey, hashes, true);
  }
  useApp.getState().persist();
  useApp.getState().openSidebarTab("explorer");
  useApp.getState().appendConsole("info", `[${t("deviceFiles.log.loadedProject", { path: dirPath, title: project.title, count: project.files.length })}]\n`, deviceKey);
  if (skipped.length) await showAlert(t("projects.filesSkipped"), <>{t("deviceFiles.notTextOrImage")}<ul>{skipped.map((x) => <li key={x}><code>{x}</code></li>)}</ul></>);
  return id;
}

/**
 * Projects the editor uploaded to a device: folders under /sd holding a
 * b2op-project.json, or the root itself on a board without an SD card.
 */
export async function listHubProjects(deviceKey: string): Promise<{ path: string; title: string }[]> {
  const device = useApp.getState().devices[deviceKey]?.handle.files;
  if (!device) return [];
  const projectAt = async (path: string, fallback: string): Promise<{ path: string; title: string } | null> => {
    const inside = await device.ls(path).catch(() => []);
    if (!inside.some((x) => !x.isDir && x.name === MANIFEST_NAME)) return null;
    let title = fallback;
    try {
      const m = parseManifest(new TextEncoder().encode(await device.readFile(devJoin(path, MANIFEST_NAME))));
      if (m?.title) title = m.title;
    } catch { /* keep the fallback */ }
    return { path, title };
  };
  if (isSingleProjectDevice(deviceKey)) {
    const p = await projectAt("/", t("deviceFiles.projectFallback"));
    return p ? [p] : [];
  }
  const out: { path: string; title: string }[] = [];
  for (const e of await device.ls("/sd")) {
    if (!e.isDir) continue;
    const p = await projectAt(devJoin("/sd", e.name), e.name);
    if (p) out.push(p);
  }
  return out.sort((a, b) => a.title.localeCompare(b.title));
}
