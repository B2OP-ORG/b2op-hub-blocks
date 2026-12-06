import {
  Blocks, File, FileArchive, FileBox, FileBraces, FileCode, FileCog, FileDigit, FileImage, FileLock, FileMusic, FilePlay,
  FileSpreadsheet, FileTerminal, FileText, FileType, Folder, Gamepad2, Monitor, type LucideIcon,
} from "lucide-react";
import { fileMode, type ProjectFile } from "../../project/format";
import type { MessageKey } from "../../i18n";
import { isRemoteFile } from "../../remote/layout";
import { isSceneFile } from "../../scene/project";

/** How a file shows up in lists and tabs. `color` "accent" / "dim" follow the palette. */
export interface FileKind {
  icon: LucideIcon;
  color: string;
  /** Message key of the type's short name, e.g. "Python", "Image". */
  label: MessageKey;
}

const PYTHON: FileKind = { icon: FileCode, color: "accent", label: "files.kinds.python" };
const BLOCKS: FileKind = { icon: Blocks, color: "#d97706", label: "files.kinds.blocks" };
const SCENE: FileKind = { icon: Monitor, color: "#7c3aed", label: "files.kinds.scene" };
const REMOTE: FileKind = { icon: Gamepad2, color: "#db2777", label: "files.kinds.remote" };
const IMAGE: FileKind = { icon: FileImage, color: "#0d9488", label: "files.kinds.image" };
const UNKNOWN: FileKind = { icon: File, color: "dim", label: "files.kinds.file" };
export const FOLDER_KIND: FileKind = { icon: Folder, color: "#d97706", label: "files.kinds.folder" };

const kinds = (exts: string[], kind: FileKind) => exts.map((e) => [e, kind] as const);

/** File kinds by lower-case extension. The hub's SD card can hold anything, so this goes past what the editor opens. */
const BY_EXT = new Map<string, FileKind>([
  ...kinds(["py", "pyi"], PYTHON),
  ...kinds(["mpy"], { icon: FileBox, color: "#0891b2", label: "files.kinds.mpy" }),
  ...kinds(["png", "jpg", "jpeg", "gif", "bmp", "webp", "svg", "ico", "tga", "ppm", "pgm", "pbm"], IMAGE),
  ...kinds(["json", "jsonc", "json5"], { icon: FileBraces, color: "#ca8a04", label: "files.kinds.json" }),
  ...kinds(["txt", "md", "markdown", "rst", "log", "rtf"], { icon: FileText, color: "dim", label: "files.kinds.text" }),
  ...kinds(["csv", "tsv"], { icon: FileSpreadsheet, color: "#16a34a", label: "files.kinds.spreadsheet" }),
  ...kinds(["ini", "cfg", "conf", "config", "toml", "yaml", "yml", "env", "properties", "xml"], { icon: FileCog, color: "#64748b", label: "files.kinds.config" }),
  ...kinds(["wav", "mp3", "ogg", "flac", "aac", "m4a", "pcm", "mid", "midi"], { icon: FileMusic, color: "#e11d48", label: "files.kinds.audio" }),
  ...kinds(["mp4", "avi", "mov", "mkv", "webm", "mjpeg", "mjpg"], { icon: FilePlay, color: "#9333ea", label: "files.kinds.video" }),
  ...kinds(["zip", "tar", "gz", "tgz", "bz2", "xz", "7z", "rar"], { icon: FileArchive, color: "#a16207", label: "files.kinds.archive" }),
  ...kinds(["bin", "hex", "elf", "img", "uf2", "dat", "dfu"], { icon: FileDigit, color: "#475569", label: "files.kinds.binary" }),
  ...kinds(["ttf", "otf", "woff", "woff2", "bdf", "pcf", "fnt"], { icon: FileType, color: "#2563eb", label: "files.kinds.font" }),
  ...kinds(["sh", "bash", "bat", "cmd", "ps1"], { icon: FileTerminal, color: "#15803d", label: "files.kinds.script" }),
  ...kinds(["c", "h", "cpp", "hpp", "cc", "js", "mjs", "ts", "html", "htm", "css"], { icon: FileCode, color: "#64748b", label: "files.kinds.source" }),
  ...kinds(["pem", "crt", "cer", "der", "key", "pub"], { icon: FileLock, color: "#b45309", label: "files.kinds.certificate" }),
]);

/** Kind of a file from its name alone (device listings, where the content isn't loaded). */
export function fileKindByName(name: string): FileKind {
  if (isRemoteFile(name)) return REMOTE;
  const base = name.slice(name.lastIndexOf("/") + 1);
  const dot = base.lastIndexOf(".");
  if (dot <= 0) return UNKNOWN; // no extension, or a dotfile like ".hidden"
  return BY_EXT.get(base.slice(dot + 1).toLowerCase()) ?? UNKNOWN;
}

/** Kind of a project file: the content tells scenes and blocks apart from plain Python. */
export function fileKindOf(file: ProjectFile): FileKind {
  if (file.asset) return IMAGE;
  if (isSceneFile(file)) return SCENE;
  if (/\.pyi?$/i.test(file.name)) return fileMode(file) === "blocks" ? BLOCKS : PYTHON;
  return fileKindByName(file.name);
}
