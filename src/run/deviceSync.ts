// Mirrors projects into /sd/<project>/ on hubs and runs them. Boards without
// an SD card hold a single project in / instead (see claimRoot). Every
// operation targets one device (by key); several devices run in parallel, each
// with its own transfer progress, upload record and Reload target.

import { useApp, deviceLabel } from "../state/store";
import type { FilesFacet } from "../device/drivers/types";
import type { MultiFileProject, ProjectFile } from "../project/format";
import { fileHash, hashContent } from "../project/format";
import { MANIFEST_NAME, manifestOf, manifestText, parseManifest } from "../project/serialize";
import { getAssetBytes } from "../project/assets";
import { ancestorDirs, devJoin } from "../project/paths";
import { sanitizeFilename } from "../utils/sanitize";
import { holdsFirmwareFiles, isFirmwareFile } from "../device/firmwareFs";

import { CancelledError } from "../device/protocol";
import { boundConnected, boundEntry, defaultDevice, resolveRunPlan, runnableKeys, type PlanItem } from "./runPlan";
import { stop } from "./connections";
import { LiveUnsupportedError, killLiveRun, startLiveRun } from "./live/liveRun";
import { t, t as tr } from "../i18n";

/** Shows an error/notice to the user; registered by the UI (see App.tsx). */
type AlertHandler = (title: string, body: string) => Promise<void>;
let alertHandler: AlertHandler = async () => {};

export function setSyncAlertHandler(h: AlertHandler): void {
  alertHandler = h;
}

const showAlert: AlertHandler = (title, body) => alertHandler(title, body);

/** What a single-project device holds that another project's upload would replace. */
export interface RootReplaceInfo {
  /** Device label. */
  device: string;
  /** Project being uploaded. */
  project: string;
  /** Title of the editor project found there (from its manifest), if any. */
  existing: string | null;
  /** Top-level entries that would be deleted ("name" / "name/"). */
  entries: string[];
}

/** Asks whether to wipe a single-project device's files; registered by the UI. */
type ReplaceRootConfirm = (info: RootReplaceInfo) => Promise<boolean>;
let replaceRootConfirm: ReplaceRootConfirm = async () => false;

export function setReplaceRootConfirm(h: ReplaceRootConfirm): void {
  replaceRootConfirm = h;
}

export { CancelledError };

/** Device folder a project uploads into on a hub with an SD card. */
export function projectRoot(title: string): string {
  return "/sd/" + sanitizeFilename(title);
}

/**
 * Whether a device keeps one project in / (boards without an SD card, per the
 * HELLO `sd` feature) instead of one folder per project under /sd.
 */
export function isSingleProjectDevice(deviceKey: string): boolean {
  const h = useApp.getState().devices[deviceKey]?.handle;
  return !!h?.files && !!h.profile && !h.profile.features.includes("sd");
}

/** Device folder a project uploads into on one device: / or /sd/<project>. */
export function projectRootOn(deviceKey: string, title: string): string {
  return isSingleProjectDevice(deviceKey) ? "/" : projectRoot(title);
}

/** FAT-safe single path segment; keeps case and extension. */
export function sanitizeSegment(seg: string): string {
  const s = seg.replace(/[^A-Za-z0-9._-]+/g, "_").replace(/^\.+/, "_");
  return s || "_";
}

export function deviceRelPath(rel: string): string {
  return rel.split("/").map(sanitizeSegment).join("/");
}

/** Absolute device path for a project file on a hub with an SD card. */
export function devicePathFor(title: string, rel: string): string {
  return projectRoot(title) + "/" + deviceRelPath(rel);
}

/** Absolute path of a project file on one device. */
export function devicePathOn(deviceKey: string, title: string, rel: string): string {
  return devJoin(projectRootOn(deviceKey, title), deviceRelPath(rel));
}

function isUnknownKind(e: unknown): boolean {
  return /unknown kind/i.test((e as Error)?.message ?? "");
}

/**
 * Make sure every directory in `dirs` (absolute, any order) exists. Uses LS to
 * skip existing ones so firmware without MKDIR still works for existing dirs.
 */
export async function ensureDirs(device: Pick<FilesFacet, "ls" | "mkdir">, dirs: string[]): Promise<void> {
  const all = new Set<string>();
  for (const d of dirs) {
    const segs = d.split("/").filter(Boolean);
    for (let i = 1; i <= segs.length; i++) all.add("/" + segs.slice(0, i).join("/"));
  }
  const sorted = [...all].sort((a, b) => a.split("/").length - b.split("/").length || a.localeCompare(b));
  const listing = new Map<string, Map<string, boolean> | null>(); // parent → name → isDir
  const exists = new Set<string>(["/", "/sd"]);
  for (const dir of sorted) {
    if (exists.has(dir)) continue;
    const parent = dir.slice(0, dir.lastIndexOf("/")) || "/";
    const name = dir.slice(dir.lastIndexOf("/") + 1);
    if (!listing.has(parent)) {
      try {
        const entries = await device.ls(parent);
        listing.set(parent, new Map(entries.map((e) => [e.name, e.isDir])));
      } catch {
        listing.set(parent, null);
      }
    }
    const entries = listing.get(parent);
    const found = entries?.get(name);
    if (found === true) { exists.add(dir); continue; }
    if (found === false) throw new Error(t("runs.sync.isFile", { dir }));
    try {
      await device.mkdir(dir);
    } catch (e) {
      if (isUnknownKind(e)) {
        throw new Error(t("runs.sync.noMkdir", { dir }));
      }
      throw new Error(t("runs.sync.mkdirFailed", { dir, error: (e as Error).message }));
    }
    exists.add(dir);
    listing.set(dir, new Map());
  }
}

/** The device's session, failing with a user-facing message when it's gone or can't do `what`. */
function sessionFor(key: string) {
  const d = useApp.getState().devices[key];
  if (!d) throw new Error(t("runs.sync.gone"));
  return d;
}

function filesOf(key: string): FilesFacet {
  const f = sessionFor(key).handle.files;
  if (!f) throw new Error(t("runs.sync.noStorage", { device: deviceLabel(useApp.getState(), key) }));
  return f;
}

// ── Single-project devices ───────────────────────────────────────────────────

/** Session handle → id of the project known to own its root (checked once per connection). */
const rootOwner = new WeakMap<object, string>();

/** Delete a file or folder (recursively). Folders go once empty (littlefs RM removes empty dirs). */
async function removeTree(deviceKey: string, files: FilesFacet, path: string, isDir: boolean): Promise<void> {
  if (useApp.getState().devices[deviceKey]?.transferCancel) throw new CancelledError();
  if (isDir) for (const e of await files.ls(path)) await removeTree(deviceKey, files, devJoin(path, e.name), e.isDir);
  try {
    await files.rm(path);
  } catch (e) {
    throw new Error(t("runs.sync.deleteFailed", { path, error: (e as Error).message }));
  }
}

/**
 * Everything under `dir` that isn't the firmware's (see device/firmwareFs.ts):
 * folders without firmware files whole, folders with them looked into.
 */
async function userEntries(files: FilesFacet, dir = "/"): Promise<{ path: string; isDir: boolean }[]> {
  const out: { path: string; isDir: boolean }[] = [];
  for (const e of await files.ls(dir)) {
    const path = devJoin(dir, e.name);
    if (e.isDir && holdsFirmwareFiles(path)) out.push(...(await userEntries(files, path)));
    else if (e.isDir || !isFirmwareFile(path)) out.push({ path, isDir: e.isDir });
  }
  return out;
}

/**
 * Make sure `p` may use the root of a single-project device. The root is
 * this project's when it holds nothing but firmware files or its manifest
 * is this project's (same id, or what this browser last uploaded / loaded).
 * Anything else: ask, then delete it all (never the firmware's files) and
 * forget every upload record of the device. Rejects with CancelledError when the user says no.
 */
async function claimRoot(deviceKey: string, p: MultiFileProject): Promise<void> {
  const handle = sessionFor(deviceKey).handle;
  if (rootOwner.get(handle) === p.id) return;
  const files = filesOf(deviceKey);
  const entries = await userEntries(files);
  let ours = false;
  let existing: string | null = null;
  if (entries.some((e) => !e.isDir && e.path === "/" + MANIFEST_NAME)) {
    try {
      const text = await files.readFile("/" + MANIFEST_NAME);
      const m = parseManifest(new TextEncoder().encode(text));
      const last = useApp.getState().uploadsFor(p.id)[deviceKey]?.[MANIFEST_NAME];
      ours = m?.id === p.id || last === hashContent(text);
      existing = m?.title || null;
    } catch { /* unreadable: treat as someone else's */ }
  }
  if (entries.length === 0) {
    // Empty (new or wiped elsewhere): earlier upload records are stale.
    useApp.getState().recordUpload(p.id, deviceKey, {}, true);
  } else if (!ours) {
    const ok = await replaceRootConfirm({
      device: deviceLabel(useApp.getState(), deviceKey),
      project: p.title,
      existing,
      entries: entries.map((e) => e.path.slice(1) + (e.isDir ? "/" : "")).sort(),
    });
    if (!ok) throw new CancelledError();
    const startedAt = Date.now();
    useApp.getState().setTransfer(deviceKey, { label: t("runs.sync.deleting"), sent: 0, total: 0, startedAt });
    try {
      for (const e of entries) await removeTree(deviceKey, files, e.path, e.isDir);
    } finally {
      useApp.getState().setTransfer(deviceKey, null);
    }
    useApp.getState().forgetDeviceUploads(deviceKey);
    useApp.getState().appendConsole("info", `[${t("runs.log.cleared", { count: entries.length })}]\n`, deviceKey);
  }
  rootOwner.set(handle, p.id);
}

/** Upload bytes to one device with its progress / cancel handling. */
export async function uploadWithProgress(
  deviceKey: string,
  path: string,
  bytes: Uint8Array,
  label: string,
  opts: { allowRoot?: boolean; fileIndex?: number; fileCount?: number; startedAt?: number } = {},
): Promise<void> {
  const files = filesOf(deviceKey);
  const { setTransfer, transferSignal } = useApp.getState();
  const startedAt = opts.startedAt ?? Date.now();
  setTransfer(deviceKey, { label, sent: 0, total: bytes.length, startedAt, fileIndex: opts.fileIndex, fileCount: opts.fileCount });
  // Cancel aborts this signal: the hub gets ABORT and this rejects with
  // CancelledError only after it confirms (overlay shows "Cancelling…" until then).
  await files.upload(path, bytes, {
    policy: { allowRoot: opts.allowRoot ?? false },
    autoRun: false,
    signal: transferSignal(deviceKey),
    onProgress: (sent, total) => {
      useApp.getState().setTransfer(deviceKey, { label, sent, total, startedAt, fileIndex: opts.fileIndex, fileCount: opts.fileCount });
    },
  });
}

const syncing = new Set<string>();

/** Whether a project upload is running (on `deviceKey`, or on any device). */
export function isSyncing(deviceKey?: string): boolean {
  return deviceKey ? syncing.has(deviceKey) : syncing.size > 0;
}

export interface SyncOptions {
  mode: "changed" | "all";
  /** Restrict to these file ids (still subject to `mode`). */
  onlyFileIds?: string[];
  /** Only the project manifest (live mode: the hub's project for hub.net). */
  manifestOnly?: boolean;
}

export interface SyncResult {
  uploaded: number;
  unchanged: number;
}

/** Files that would be uploaded to a device by a "changed" sync. */
export function changedFiles(p: MultiFileProject, deviceKey: string): ProjectFile[] {
  const hashes = useApp.getState().uploadsFor(p.id)[deviceKey] ?? {};
  return p.files.filter((f) => hashes[f.name] !== fileHash(f));
}

/**
 * Upload a project's files to /sd/<project>/ on one device (/ on boards
 * without an SD card; see claimRoot). Throws on failure;
 * progress and per-file hashes are recorded as it goes so a partial sync isn't repeated.
 */
export async function syncProject(projectId: string, deviceKey: string, opts: SyncOptions): Promise<SyncResult> {
  const device = filesOf(deviceKey);
  const p = await useApp.getState().loadAnyProject(projectId);
  if (!p) throw new Error(t("runs.sync.noProject"));
  if (syncing.has(deviceKey)) throw new Error(t("runs.sync.busy"));
  syncing.add(deviceKey);
  try {
    const single = isSingleProjectDevice(deviceKey);
    if (single) await claimRoot(deviceKey, p);
    const pool = opts.manifestOnly ? [] : opts.onlyFileIds ? p.files.filter((f) => opts.onlyFileIds!.includes(f.id)) : p.files;
    const todo = opts.mode === "all" ? pool : changedFiles(p, deviceKey).filter((f) => pool.includes(f));
    const root = projectRootOn(deviceKey, p.title);

    const dirs = [root];
    for (const f of todo) for (const d of ancestorDirs(f.name)) dirs.push(devJoin(root, deviceRelPath(d)));
    if (opts.mode === "all" && !opts.onlyFileIds) for (const d of p.folders) dirs.push(devJoin(root, deviceRelPath(d)));
    await ensureDirs(device, dirs);

    const startedAt = Date.now();
    let i = 0;
    // The manifest (title, id, hub bindings, modes, folders; no original images)
    // travels with the project so "Open from hub" gets it back as it was. The
    // firmware reads `hubs` to find the file it runs, so their entries name
    // the files as they are on the hub (deviceRelPath).
    if (!opts.onlyFileIds) {
      const m = manifestOf(p, { originals: false });
      if (m.hubs) m.hubs = m.hubs.map((h) => ({ ...h, entry: deviceRelPath(h.entry) }));
      const text = manifestText(m);
      const h = hashContent(text);
      const done = useApp.getState().uploadsFor(projectId)[deviceKey]?.[MANIFEST_NAME];
      if (opts.mode === "all" || done !== h) {
        await uploadWithProgress(deviceKey, devJoin(root, MANIFEST_NAME), new TextEncoder().encode(text), t("deviceFiles.uploading", { name: MANIFEST_NAME }), { allowRoot: single });
        useApp.getState().recordUpload(projectId, deviceKey, { [MANIFEST_NAME]: h });
      }
    }
    for (const f of todo) {
      i++;
      const path = devJoin(root, deviceRelPath(f.name));
      const bytes = f.asset ? await getAssetBytes(f.asset.hash) : new TextEncoder().encode(f.content);
      if (!bytes) {
        useApp.getState().appendConsole("err", `[${t("runs.log.uploadSkipped", { name: f.name })}]\n`, deviceKey);
        continue;
      }
      await uploadWithProgress(deviceKey, path, bytes, t("deviceFiles.uploading", { name: f.name }), { allowRoot: single, fileIndex: i, fileCount: todo.length, startedAt });
      useApp.getState().recordUpload(projectId, deviceKey, { [f.name]: fileHash(f) });
      useApp.getState().appendConsole("info", `[${t("runs.log.uploadFile", { path, bytes: bytes.length })}]\n`, deviceKey);
    }
    return { uploaded: todo.length, unchanged: pool.length - todo.length };
  } finally {
    syncing.delete(deviceKey);
    useApp.getState().setTransfer(deviceKey, null);
  }
}

/** Report a transfer error consistently (console + popup); cancellation is quiet. */
async function report(action: "upload" | "run", e: unknown, deviceKey?: string): Promise<void> {
  const { appendConsole } = useApp.getState();
  if (e instanceof CancelledError) {
    // The protocol layer already sent ABORT for the cancelled stream.
    appendConsole("info", `[${t("deviceFiles.log.cancelled", { op: t(`runs.ops.${action}`) })}]\n`, deviceKey);
    return;
  }
  const msg = (e as Error).message;
  appendConsole("err", `[${t("deviceFiles.log.failed", { op: t(`runs.ops.${action}`), error: msg })}]\n`, deviceKey);
  const device = deviceKey && useApp.getState().devices[deviceKey] ? deviceLabel(useApp.getState(), deviceKey) : null;
  await showAlert(device ? t(`runs.failedOn.${action}`, { device }) : t(`runs.failed.${action}`), msg);
}

/**
 * Devices an upload of `p` goes to by default: its connected bound hubs, else
 * the active device. Empty when none is connected.
 */
export function uploadTargets(p: MultiFileProject): string[] {
  const bound = boundConnected(p);
  if (bound.length) return bound;
  const d = defaultDevice();
  return d ? [d] : [];
}

/** Upload a project to the given devices (default: uploadTargets). Resolves to whether all succeeded. */
export async function uploadProject(projectId: string, mode: "changed" | "all", deviceKeys?: string[]): Promise<boolean> {
  const p = await useApp.getState().loadAnyProject(projectId).catch(() => null);
  if (!p) return false;
  const keys = deviceKeys ?? uploadTargets(p);
  if (keys.length === 0) {
    await showAlert(t("storage.noHubTitle"), t("storage.noHubBody"));
    return false;
  }
  const results = await Promise.all(keys.map(async (key) => {
    try {
      const r = await syncProject(projectId, key, { mode });
      useApp.getState().appendConsole("info", r.uploaded === 0
        ? `[${t("runs.log.upToDate")}]\n`
        : `[${r.unchanged ? t("runs.log.uploadedUnchanged", { count: r.uploaded, unchanged: r.unchanged }) : t("runs.log.uploaded", { count: r.uploaded })}]\n`, key);
      return true;
    } catch (e) {
      await report("upload", e, key);
      return false;
    }
  }));
  return results.every(Boolean);
}

/** Upload one file of the active project (default: to the upload targets). */
export async function uploadFile(fileId: string, deviceKeys?: string[]): Promise<boolean> {
  const p = useApp.getState().mfp;
  const keys = deviceKeys ?? uploadTargets(p);
  if (keys.length === 0) {
    await showAlert(t("storage.noHubTitle"), t("storage.noHubBody"));
    return false;
  }
  const results = await Promise.all(keys.map(async (key) => {
    try {
      await syncProject(p.id, key, { mode: "all", onlyFileIds: [fileId] });
      return true;
    } catch (e) {
      await report("upload", e, key);
      return false;
    }
  }));
  return results.every(Boolean);
}

// ── Running ──────────────────────────────────────────────────────────────────

/** What a device runs; Reload runs it again. */
export type RunTarget =
  | { kind: "entry"; projectId: string; entry: string }
  | { kind: "path"; path: string };

type BeforeRunHook = (deviceKey: string, target: RunTarget) => Promise<void>;
let beforeRun: BeforeRunHook | null = null;

/**
 * Called right before every RUN the editor sends (after uploading). Throwing
 * aborts that device's run with the message. Used by the remote controller to
 * define its controls before the program starts.
 */
export function setBeforeRunHook(hook: BeforeRunHook | null): void {
  beforeRun = hook;
}

const lastRun = new Map<string, RunTarget>();

/** What a device was last started with by the editor. */
export function lastRunOf(deviceKey: string): RunTarget | undefined {
  return lastRun.get(deviceKey);
}

/** Connected devices last started with a file of `projectId`. */
export function projectDevices(projectId: string): string[] {
  const s = useApp.getState();
  return s.deviceOrder.filter((k) => {
    const t = lastRun.get(k);
    return t?.kind === "entry" && t.projectId === projectId;
  });
}

async function startProgram(deviceKey: string, path: string, target: RunTarget): Promise<void> {
  const program = sessionFor(deviceKey).handle.program;
  if (!program) throw new Error(t("runs.cantRun", { device: deviceLabel(useApp.getState(), deviceKey) }));
  if (beforeRun) await beforeRun(deviceKey, target);
  const { appendConsole, setRunning } = useApp.getState();
  appendConsole("info", `[${t("runs.log.run", { path })}]\n`, deviceKey);
  // Mark running before RUN: a short program's PROG_END can arrive before the
  // RUN reply resolves, and must not be overwritten afterwards.
  setRunning(deviceKey, true);
  try {
    await program.runFile(path);
  } catch (e) {
    useApp.getState().setRunning(deviceKey, false);
    throw e;
  }
}

/** Upload changed files of a project to a device and run one of its files there. */
async function runEntry(deviceKey: string, projectId: string, entry: string): Promise<boolean> {
  const p = useApp.getState().getProject(projectId);
  if (!p) return false;
  if (useApp.getState().devices[deviceKey]?.running) {
    useApp.getState().appendConsole("info", `[${t("runs.log.alreadyRunning")}]\n`, deviceKey);
    return false;
  }
  const target: RunTarget = { kind: "entry", projectId, entry };
  lastRun.set(deviceKey, target);
  if (p.settings.liveMode) return runEntryLive(deviceKey, p, entry, target);
  try {
    await syncProject(projectId, deviceKey, { mode: "changed" });
    await startProgram(deviceKey, devicePathOn(deviceKey, p.title, entry), target);
    return true;
  } catch (e) {
    await report("run", e, deviceKey);
    return false;
  }
}

/** Whether Python source uses hub.net (live mode then uploads the project manifest). */
export function usesHubNet(src: string): boolean {
  return /\bhub\.net\b|from\s+hub\s+import\s+[^\n]*\bnet\b|import\s+hub\.net\b/.test(src);
}

/** Live mode: run the file here in the browser; the hub runs a live session (nothing is uploaded). */
async function runEntryLive(deviceKey: string, p: MultiFileProject, entry: string, target: RunTarget): Promise<boolean> {
  try {
    // hub.net only reaches hubs running the same project: the hub finds its
    // project by the manifest next to the program, so that goes up (only it).
    if (p.files.some((f) => !f.asset && usesHubNet(f.content))) {
      await syncProject(p.id, deviceKey, { mode: "changed", manifestOnly: true });
    }
    if (beforeRun) await beforeRun(deviceKey, target);
    const files = p.files.filter((f) => !f.asset).map((f) => ({ path: deviceRelPath(f.name), text: f.content }));
    await startLiveRun({ deviceKey, name: devicePathOn(deviceKey, p.title, entry), files, entry: deviceRelPath(entry) });
    return true;
  } catch (e) {
    if (e instanceof LiveUnsupportedError) {
      await showAlert(e.title, e.message);
      return false;
    }
    await report("run", e, deviceKey);
    return false;
  }
}

/** Run plan items in parallel. Resolves to whether every device started. */
async function runItems(projectId: string, items: PlanItem[]): Promise<boolean> {
  const r = await Promise.all(items.map((i) => runEntry(i.deviceKey, projectId, i.entry)));
  return r.every(Boolean);
}

/**
 * Run the active project: every connected bound hub on its file, or main.py
 * on the active device. Resolves to whether everything started.
 */
export async function runProject(): Promise<boolean> {
  const p = useApp.getState().mfp;
  const plan = await resolveRunPlan(p);
  return plan ? runItems(p.id, plan) : false;
}

/** What `deviceKey` runs for the active project: the file it is bound to, else main.py. */
export function entryFor(deviceKey: string): string {
  return boundEntry(useApp.getState().mfp, deviceKey) ?? "main.py";
}

/** Run the active project on one device (its bound file, else main.py). */
export async function runOnDevice(deviceKey: string): Promise<boolean> {
  const p = useApp.getState().mfp;
  const entry = entryFor(deviceKey);
  if (!p.files.some((f) => f.name === entry)) {
    await showAlert(t("runs.noEntryTitle", { file: entry }), t("runs.noEntryBody", { project: p.title, file: entry }));
    return false;
  }
  return runEntry(deviceKey, p.id, entry);
}

/** Run the active project on every connected device that can run programs. */
export async function runOnAllDevices(): Promise<boolean> {
  const keys = runnableKeys();
  if (keys.length === 0) {
    await showAlert(t("storage.noHubTitle"), t("storage.noHubBody"));
    return false;
  }
  const r = await Promise.all(keys.map(runOnDevice));
  return r.every(Boolean);
}

/** Run a specific file of the active project (default: the active file) on a device (default: the active one). */
export async function runProjectFile(fileId?: string, deviceKey?: string): Promise<boolean> {
  const s = useApp.getState();
  const id = fileId ?? s.activeFileId;
  const file = s.mfp.files.find((f) => f.id === id);
  if (!file) {
    await showAlert(t("runs.noFileTitle"), t("runs.noFileBody"));
    return false;
  }
  const key = deviceKey ?? defaultDevice();
  if (!key) {
    await showAlert(runnableKeys().length ? t("runs.pickHubTitle") : t("storage.noHubTitle"), runnableKeys().length
      ? t("runs.pickHubBody")
      : t("storage.noHubBody"));
    return false;
  }
  return runEntry(key, s.mfp.id, file.name);
}

/** Run a file that already exists on a device. */
export async function runDevicePath(deviceKey: string, path: string): Promise<void> {
  const target: RunTarget = { kind: "path", path };
  lastRun.set(deviceKey, target);
  try {
    await startProgram(deviceKey, path, target);
  } catch (e) {
    await report("run", e, deviceKey);
  }
}

const reloading = new Set<string>();
type ReloadEndHook = (deviceKey: string) => void;
let reloadEnd: ReloadEndHook | null = null;

/** Called when a device's reload has finished (started again or not). */
export function setReloadEndHook(hook: ReloadEndHook | null): void {
  reloadEnd = hook;
}

/** Whether a reload is stopping / restarting a program (on `deviceKey`, or anywhere). */
export function isReloading(deviceKey?: string): boolean {
  return deviceKey ? reloading.has(deviceKey) : reloading.size > 0;
}

/**
 * Reload one device: stop its program (if running), upload changed files and
 * run its last run target again (its role entry / main.py when nothing was run
 * yet). Resolves to whether the program started.
 */
export async function reloadProgram(deviceKey: string): Promise<boolean> {
  const st = useApp.getState();
  const d = st.devices[deviceKey];
  if (!d?.handle.program || reloading.has(deviceKey) || syncing.has(deviceKey)) return false;
  reloading.add(deviceKey);
  try {
    if (d.running) {
      try {
        await d.handle.program.stop();
        killLiveRun(deviceKey);
        useApp.getState().setRunning(deviceKey, false);
        useApp.getState().appendConsole("info", `[${tr("runs.log.reload")}]\n`, deviceKey);
      } catch (e) {
        useApp.getState().appendConsole("err", `[${tr("runs.log.reloadStopFailed", { error: (e as Error).message })}]\n`, deviceKey);
        return false;
      }
    }
    const t = lastRun.get(deviceKey);
    const mfp = useApp.getState().mfp;
    if (t?.kind === "path") {
      await runDevicePath(deviceKey, t.path);
      return !!useApp.getState().devices[deviceKey]?.running;
    }
    if (t?.kind === "entry" && t.projectId === mfp.id && mfp.files.some((f) => f.name === t.entry)) {
      return await runEntry(deviceKey, t.projectId, t.entry);
    }
    return await runOnDevice(deviceKey);
  } finally {
    reloading.delete(deviceKey);
    reloadEnd?.(deviceKey);
  }
}

/**
 * Reload the active project: every device running it, or a fresh Run when
 * none is. Resolves to whether everything started.
 */
export async function reloadProject(): Promise<boolean> {
  const s = useApp.getState();
  const keys = projectDevices(s.mfp.id).filter((k) => s.devices[k]?.running);
  if (keys.length === 0) return runProject();
  const r = await Promise.all(keys.map(reloadProgram));
  return r.every(Boolean);
}

/** Devices Stop affects: those running the active project, else every running device. */
export function stopTargets(): string[] {
  const s = useApp.getState();
  const mine = projectDevices(s.mfp.id).filter((k) => s.devices[k]?.running);
  return mine.length ? mine : s.deviceOrder.filter((k) => s.devices[k]?.running);
}

/** Stop the programs of `stopTargets()`. */
export async function stopProject(): Promise<void> {
  await Promise.all(stopTargets().map(stop));
}

/**
 * True when a file's content differs from what was last uploaded to any of
 * `deviceKeys` (never uploaded counts as changed). No devices: false.
 */
export function isFileUnsynced(projectId: string, file: ProjectFile, deviceKeys: readonly string[]): boolean {
  if (deviceKeys.length === 0) return false;
  const uploads = useApp.getState().uploadsFor(projectId);
  const h = fileHash(file);
  return deviceKeys.some((k) => uploads[k]?.[file.name] !== h);
}
