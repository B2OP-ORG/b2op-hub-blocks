// Where a project is stored.

export type ProjectSource =
  /** This browser's storage (localStorage + IndexedDB for images). */
  | { kind: "local" }
  /** Guest session: in memory only, gone when the tab closes. */
  | { kind: "memory" }
  /** A project folder on disk the user opened on its own. */
  | { kind: "folder"; rootId: string }
  /** A subfolder of a workspace folder (a folder of projects). */
  | { kind: "workspace"; rootId: string; dir: string };

export const LOCAL: ProjectSource = { kind: "local" };

export function isOnDisk(s: ProjectSource | undefined): s is Extract<ProjectSource, { rootId: string }> {
  return s?.kind === "folder" || s?.kind === "workspace";
}
