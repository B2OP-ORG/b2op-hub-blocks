import type { PythonPanelKind } from "../../settings/storage";
import { fileMode, type ProjectFile } from "../../project/format";
import { isRemoteFile } from "../../remote/layout";
import { isSceneFile } from "../../scene/project";

/** Which Python panel `file`'s editor has (blocks or scene file), or null for none. */
export function pythonPanelKind(file: ProjectFile): PythonPanelKind | null {
  if (isRemoteFile(file.name) || file.asset) return null;
  if (isSceneFile(file)) return "scene";
  return /\.py$/i.test(file.name) && fileMode(file) === "blocks" ? "blocks" : null;
}

/** `file`'s editor has a generated-Python panel (blocks or scene file). */
export function fileHasPythonPanel(file: ProjectFile): boolean {
  return pythonPanelKind(file) !== null;
}

/** Width of the separator between the editor and the Python panel. */
export const PY_SEPARATOR = 3;
