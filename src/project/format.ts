import { newId } from "../utils/id";
import { APP_VERSION } from "../version/versions";
import { t } from "../i18n";
import { migrateRoles } from "./legacyRoles";

export type ProjectType = "blocks" | "python";

export const PROJECT_FORMAT = "b2op-hub-blocks";
export const PROJECT_VERSION = "2.0.0";

// ── Project settings (per-file, saved inside project JSON) ───────────────────

export interface ProjectSettings {
  /** When true, Run executes generated Python in Pyodide and sends KIND_CMD frames to the device. */
  liveMode: boolean;
  /**
   * Board the project is written for (HELLO board_name, e.g. "B2OP Hub"):
   * decides which blocks the toolbox offers. Unset: the connected board type
   * when there is exactly one, else the B2OP Hub. `fileBoards` may override it.
   */
  board?: string;
  /** Per-file board override (project path → HELLO board_name), e.g. a file run by a different kind of hub. */
  fileBoards?: Record<string, string>;
}

export const DEFAULT_SETTINGS: ProjectSettings = {
  liveMode: false,
};

export interface BlocksProject {
  format: "b2op-hub-blocks";
  version: string;
  type: "blocks";
  title: string;
  createdAt: string;
  settings: ProjectSettings;
  workspace: unknown; // Blockly JSON serialization
}

export interface PythonProject {
  format: "b2op-hub-blocks";
  version: string;
  type: "python";
  title: string;
  createdAt: string;
  settings: ProjectSettings;
  source: string;
}

export type AnyProject = BlocksProject | PythonProject;

/** Parse and validate a project from unknown JSON. Returns null if not a recognised format. */
export function parseProject(raw: unknown): { project: AnyProject; stale: boolean } | null {
  if (!raw || typeof raw !== "object") return null;
  const p = raw as Record<string, unknown>;
  if (p.format !== "b2op-hub-blocks") return null;
  if (p.type !== "blocks" && p.type !== "python") return null;
  const project = p as unknown as AnyProject;
  const stale = p.format !== "b2op-hub-blocks" || project.version !== PROJECT_VERSION;
  project.settings = { ...DEFAULT_SETTINGS, ...(project.settings ?? {}) };
  return { project, stale };
}

export function newBlocksProject(title = "Untitled"): BlocksProject {
  return {
    format: "b2op-hub-blocks",
    version: PROJECT_VERSION,
    type: "blocks",
    title,
    createdAt: new Date().toISOString(),
    settings: { ...DEFAULT_SETTINGS },
    workspace: {
      blocks: {
        languageVersion: 0,
        blocks: [
          { type: "when_program_starts", x: 40, y: 40 },
          { type: "program_forever", x: 40, y: 160 },
        ],
      },
    },
  };
}

export function newPythonProject(title = "Untitled"): PythonProject {
  return {
    format: "b2op-hub-blocks",
    version: PROJECT_VERSION,
    type: "python",
    title,
    createdAt: new Date().toISOString(),
    settings: { ...DEFAULT_SETTINGS },
    source: "",
  };
}

// ── Multi-file project ────────────────────────────────────────────────────────

export type FileMode = "blocks" | "python";

/** Crop rectangle in source image pixels. */
export interface CropRect { x: number; y: number; w: number; h: number }

/**
 * The full image an image file was made from (kept so crops / resizes can be
 * redone or undone at full quality). Never uploaded to the hub.
 */
export interface ImageSource {
  hash: string;
  type: string;
  size: number;
  width: number;
  height: number;
  /** Part of the source shown (absent = all of it). */
  crop?: CropRect;
}

/** A binary project file's bytes, kept in the asset store (project/assets.ts). */
export interface AssetRef {
  /** SHA-256 hex of the bytes (the asset store key). */
  hash: string;
  /** MIME type, e.g. "image/png". */
  type: string;
  /** Byte size. */
  size: number;
  /** Image size in px, when known. */
  width?: number;
  height?: number;
  /** Image files: the original these bytes were rendered from. */
  source?: ImageSource;
}

export interface ProjectFile {
  id: string;
  /** Project-relative path using "/" separators, e.g. "main.py" or "lib/util.py". */
  name: string;
  /** Text content. Blocks files start with the BLOCKS_HEADER_PREFIX line. */
  content: string;
  /**
   * Editor mode. Absent = derived from content (blocks if a header is present).
   * Needed because a blocks file switched to Python keeps its header line.
   */
  mode?: FileMode;
  /** Binary file (image): bytes in the asset store, `content` is "". */
  asset?: AssetRef;
}

/**
 * Which file a hub runs: "the hub with chip id 3C84… runs a.py". Saved with
 * the project (and in its manifest on the hub, where the firmware looks itself
 * up to run its file at boot / from the menu).
 */
export interface HubBinding {
  /** Chip id the hub reports in HELLO (12 hex digits). */
  chipId: string;
  /** Project path of the file the hub runs. */
  entry: string;
  /** The hub's friendly name when last seen (shown while it isn't connected; message target). */
  name?: string;
}

/**
 * A file of a role from before hub bindings (editor < 2.12) whose hub this
 * browser didn't know: kept so the user can pick a hub for it.
 */
export interface UnassignedEntry {
  /** The old role's name, e.g. "Robot 2". */
  name: string;
  entry: string;
}

/** `format` of a saved project (the editor's name). */
export const MFP_FORMAT = "b2op-hub";
/** `format` of projects saved before they were versioned (their `version` was always "3.0.0"). */
export const LEGACY_MFP_FORMAT = "b2op-hub-v3";

export interface MultiFileProject {
  format: typeof MFP_FORMAT;
  /**
   * Editor version that last saved the project (see projectCompat in
   * version/versions.ts). Missing: saved before projects were versioned.
   */
  version?: string;
  id: string;
  title: string;
  createdAt: string;
  updatedAt: string;
  settings: ProjectSettings;
  files: ProjectFile[];
  /** Explicit (possibly empty) folders, project-relative, no trailing slash. */
  folders: string[];
  openFileIds: string[];
  activeFileId: string;
  /** Which hub runs which file. Empty: Run starts main.py on the active device. */
  hubs: HubBinding[];
  /** Files of old roles still waiting for a hub (see UnassignedEntry). */
  unassigned?: UnassignedEntry[];
}

export const BLOCKS_HEADER_PREFIX = "# __blocks__: ";
export const BLOCKS_HEADER_RE = /^# __blocks__: (.+)/;

export interface SplitContent {
  workspace: unknown | null;
  /** The header line (without newline), or null when absent / unparsable. */
  header: string | null;
  /** Content after the header line (the whole content when there is no header). */
  body: string;
}

export function splitBlocksHeader(content: string): SplitContent {
  if (!content.startsWith(BLOCKS_HEADER_PREFIX)) return { workspace: null, header: null, body: content };
  const nl = content.indexOf("\n");
  const header = nl === -1 ? content : content.slice(0, nl);
  try {
    const workspace = JSON.parse(header.slice(BLOCKS_HEADER_PREFIX.length));
    return { workspace, header: header.replace(/\r$/, ""), body: nl === -1 ? "" : content.slice(nl + 1) };
  } catch {
    return { workspace: null, header: null, body: content };
  }
}

export function withBlocksHeader(workspace: unknown, body: string): string {
  return `${BLOCKS_HEADER_PREFIX}${JSON.stringify(workspace)}\n${body}`;
}

/** Content with the blocks header (if any) removed. */
export function stripBlocksHeader(content: string): string {
  return splitBlocksHeader(content).body;
}

export function getBlocksWorkspace(file: Pick<ProjectFile, "content">): unknown | null {
  return splitBlocksHeader(file.content).workspace;
}

export function fileMode(file: ProjectFile): FileMode {
  if (file.mode) return file.mode;
  return getBlocksWorkspace(file) !== null ? "blocks" : "python";
}

export function baseName(path: string): string {
  const i = path.lastIndexOf("/");
  return i === -1 ? path : path.slice(i + 1);
}

/** Monaco language id for a project file. */
export function languageForFile(name: string): string {
  return /\.pyi?$/i.test(name) ? "python" : "plaintext";
}

export function fileToProject(file: ProjectFile, settings: ProjectSettings, createdAt: string): AnyProject {
  const title = baseName(file.name).replace(/\.py$/, "");
  if (fileMode(file) === "blocks") {
    const workspace = getBlocksWorkspace(file) ?? newBlocksProject().workspace;
    return { format: "b2op-hub-blocks", version: PROJECT_VERSION, type: "blocks", title, createdAt, settings, workspace };
  }
  return { format: "b2op-hub-blocks", version: PROJECT_VERSION, type: "python", title, createdAt, settings, source: file.content };
}

export function projectToFileContent(project: AnyProject, currentPythonPreview: string): string {
  if (project.type === "blocks") return withBlocksHeader(project.workspace, currentPythonPreview);
  return project.source;
}

/** File types kept as binary assets, by extension. */
const BINARY_TYPES: Record<string, string> = {
  png: "image/png", jpg: "image/jpeg", jpeg: "image/jpeg", gif: "image/gif", bmp: "image/bmp", webp: "image/webp",
};

/** MIME type of a binary (image) file name, or null for text files. */
export function binaryTypeOf(name: string): string | null {
  const m = /\.([a-z0-9]+)$/i.exec(name);
  return (m && BINARY_TYPES[m[1].toLowerCase()]) || null;
}

export function isAssetFile(f: Pick<ProjectFile, "asset">): f is ProjectFile & { asset: AssetRef } {
  return !!f.asset;
}

/** Change-detection hash of a file (uploads). */
export function fileHash(f: Pick<ProjectFile, "content" | "asset">): string {
  return f.asset ? `asset:${f.asset.hash}` : hashContent(f.content);
}

/** 32-bit FNV-1a over UTF-16 code units, hex. Cheap change detection for uploads. */
export function hashContent(s: string): string {
  let h = 0x811c9dc5;
  for (let i = 0; i < s.length; i++) {
    h ^= s.charCodeAt(i);
    h = Math.imul(h, 0x01000193);
  }
  return (h >>> 0).toString(16).padStart(8, "0") + ":" + s.length.toString(36);
}

export function newMainFile(kind: FileMode): ProjectFile {
  return kind === "blocks"
    ? { id: newId(), name: "main.py", content: withBlocksHeader(newBlocksProject().workspace, ""), mode: "blocks" }
    : { id: newId(), name: "main.py", content: "", mode: "python" };
}

export function newMultiFileProject(title: string = t("projects.untitled"), kind: FileMode = "blocks"): MultiFileProject {
  const main = newMainFile(kind);
  const now = new Date().toISOString();
  return {
    format: MFP_FORMAT,
    version: APP_VERSION,
    id: newId(),
    title,
    createdAt: now,
    updatedAt: now,
    settings: { ...DEFAULT_SETTINGS },
    files: [main],
    folders: [],
    openFileIds: [main.id],
    activeFileId: main.id,
    hubs: [],
  };
}

function normalizeHubs(raw: unknown): HubBinding[] {
  if (!Array.isArray(raw)) return [];
  const seen = new Set<string>();
  return raw.filter((h): h is HubBinding =>
    !!h && typeof h === "object" && typeof h.chipId === "string" && !!h.chipId && typeof h.entry === "string" && !seen.has(h.chipId) && !!seen.add(h.chipId))
    .map((h) => ({ chipId: h.chipId, entry: h.entry, ...(typeof h.name === "string" && h.name ? { name: h.name } : {}) }));
}

function normalizeUnassigned(raw: unknown): UnassignedEntry[] {
  if (!Array.isArray(raw)) return [];
  return raw.filter((u): u is UnassignedEntry => !!u && typeof u === "object" && typeof u.name === "string" && typeof u.entry === "string");
}

/** Fill defaults for projects stored by older versions (pre multi-project). */
export function normalizeProject(raw: unknown): MultiFileProject | null {
  if (!raw || typeof raw !== "object") return null;
  const p = raw as Omit<Partial<MultiFileProject>, "format"> & { format?: string };
  const legacy = p.format === LEGACY_MFP_FORMAT;
  if ((p.format !== MFP_FORMAT && !legacy) || !Array.isArray(p.files)) return null;
  const files = p.files.filter((f) => f && typeof f.id === "string" && typeof f.name === "string")
    .map((f) => ({ ...f, content: typeof f.content === "string" ? f.content : "" }))
    .map((f) => (f.asset && typeof f.asset.hash !== "string" ? { ...f, asset: undefined } : f));
  const ids = new Set(files.map((f) => f.id));
  const openFileIds = (Array.isArray(p.openFileIds) ? p.openFileIds : []).filter((id) => ids.has(id));
  const activeFileId = p.activeFileId && ids.has(p.activeFileId) ? p.activeFileId : (openFileIds[0] ?? files[0]?.id ?? "");
  if (activeFileId && !openFileIds.includes(activeFileId)) openFileIds.push(activeFileId);
  const now = new Date().toISOString();
  const id = typeof p.id === "string" ? p.id : newId();
  const settings = { ...DEFAULT_SETTINGS, ...(p.settings ?? {}) };
  let hubs = normalizeHubs(p.hubs);
  let unassigned = normalizeUnassigned(p.unassigned);
  let outFiles: ProjectFile[] = files;
  // Before 2.12: roles ("targets") with per-browser role → hub bindings.
  const oldRoles = (p as { targets?: unknown }).targets;
  if (Array.isArray(oldRoles) && oldRoles.length) {
    const m = migrateRoles(id, oldRoles, files);
    hubs = [...hubs, ...m.hubs.filter((h) => !hubs.some((x) => x.chipId === h.chipId))];
    unassigned = [...unassigned, ...m.unassigned];
    if (Object.keys(m.fileBoards).length) settings.fileBoards = { ...m.fileBoards, ...settings.fileBoards };
    outFiles = m.files;
  }
  return {
    format: MFP_FORMAT,
    // A legacy project's "3.0.0" was the file format, not an editor version.
    ...(!legacy && typeof p.version === "string" && p.version ? { version: p.version } : {}),
    id,
    title: typeof p.title === "string" && p.title.trim() ? p.title : t("projects.untitled"),
    createdAt: p.createdAt ?? now,
    updatedAt: p.updatedAt ?? p.createdAt ?? now,
    settings,
    files: outFiles,
    // ".b2op-originals" (editor data on disk) got in as a folder before: never a project folder.
    folders: Array.isArray(p.folders) ? p.folders.filter((x) => typeof x === "string" && !/^\.b2op-originals(\/|$)/.test(x)) : [],
    openFileIds,
    activeFileId,
    hubs,
    ...(unassigned.length ? { unassigned } : {}),
  };
}
