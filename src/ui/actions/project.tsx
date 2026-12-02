// Project flows: new / rename / delete / download / import / pick.

import { loadProjectAssets, sha256Hex, storeAssets } from "../../project/assets";
import { projectToZip, zipToProject } from "../../project/zip";
import { useApp, type NewProjectTarget } from "../../state/store";
import { downloadBytes, pickFile } from "../../utils/download";
import { sanitizeFilename } from "../../utils/sanitize";
import { showAlert, showConfirm, showList, showPrompt, showPromptChoice } from "../dialog";

// ── Project flows ─────────────────────────────────────────────────────────────

export async function newProjectFlow(): Promise<void> {
  const { value, text } = await showPromptChoice(
    "New project",
    "My project",
    [
      { value: "cancel", label: "Cancel" },
      { value: "python", label: "Python" },
      { value: "blocks", label: "Blocks", kind: "primary" },
    ],
    "cancel",
    {
      body: <>Name the project and choose how to write its <code>main.py</code>.</>,
      validate: (v) => (v.trim() ? null : "Name cannot be empty."),
    },
  );
  if (value === "cancel") return;
  const where = await pickSaveTarget(`Where should "${text.trim()}" be saved?`);
  if (!where) return;
  try {
    await useApp.getState().createProject(text, value, where);
  } catch (e) {
    await showAlert("Couldn't create the project", (e as Error).message);
    return;
  }
  useApp.getState().openSidebarTab("explorer");
}

/**
 * Where a new project goes: this browser, or one of the open workspace folders.
 * Asks only when a workspace is open. Null = cancelled.
 */
export async function pickSaveTarget(title: string): Promise<NewProjectTarget | null> {
  const s = useApp.getState();
  const workspaces = s.folderRoots.filter((r) => r.kind === "workspace" && r.status === "ready");
  if (workspaces.length === 0) return { kind: "local" };
  const choice = await showList(title, [
    { value: "\u0000local", label: s.guest ? "Guest session" : "This browser", detail: s.guest ? "Gone when the tab closes" : "Stored in this browser only" },
    ...workspaces.map((w) => ({ value: w.id, label: `Workspace: ${w.name}`, detail: "A new folder in the workspace" })),
  ]);
  if (choice === null) return null;
  return choice === "\u0000local" ? { kind: "local" } : { kind: "workspace", rootId: choice };
}

export async function renameProjectFlow(id: string): Promise<void> {
  const p = useApp.getState().projects.find((x) => x.id === id);
  if (!p) return;
  const title = await showPrompt("Rename project", p.title, {
    body: <>Uploads go to <code>/sd/&lt;name&gt;/</code>, so renaming means the next upload goes to a new folder (boards without an SD card keep using <code>/</code>).</>,
    validate: (v) => (v.trim() ? null : "Name cannot be empty."),
  });
  if (title === null) return;
  const err = useApp.getState().renameProject(id, title);
  if (err) await showAlert("Can't rename project", err);
}

export async function deleteProjectFlow(id: string): Promise<void> {
  const st = useApp.getState();
  const p = st.projects.find((x) => x.id === id);
  if (!p) return;
  const src = st.sourceOf(id);
  const root = "rootId" in src ? st.folderRoots.find((r) => r.id === src.rootId) : undefined;
  const body = src.kind === "workspace"
    ? <>The folder <code>{src.dir}</code> and every file in it are <b>deleted from your disk</b> (workspace <code>{root?.name}</code>). Files already on a hub's SD card are not touched. This can't be undone.</>
    : src.kind === "folder"
      ? <>The project is removed from the list. The folder <code>{root?.name}</code> and its files stay on your disk.</>
      : src.kind === "memory"
        ? "The project is removed from this guest session. This can't be undone."
        : "The project and all its files are removed from this browser. Files already on the hub's SD card are not touched. This can't be undone.";
  const ok = await showConfirm(src.kind === "folder" ? `Remove "${p.title}" from the list?` : `Delete "${p.title}"?`, body,
    { confirmLabel: src.kind === "folder" ? "Remove" : "Delete", danger: src.kind !== "folder" });
  if (!ok) return;
  try {
    await useApp.getState().deleteProject(id);
  } catch (e) {
    await showAlert("Couldn't delete the project", (e as Error).message);
  }
}

export async function downloadProjectZip(id: string): Promise<void> {
  let p;
  try {
    p = await useApp.getState().loadAnyProject(id);
  } catch (e) {
    await showAlert("Couldn't read the project", (e as Error).message);
    return;
  }
  if (!p) return;
  const assets = await loadProjectAssets(p.files).catch(() => new Map<string, Uint8Array>());
  const missing = p.files.filter((f) => f.asset && !assets.has(f.asset.hash)).map((f) => f.name);
  downloadBytes(projectToZip(p, assets), sanitizeFilename(p.title) + ".zip", "application/zip");
  if (missing.length) await showAlert("Some files were left out", `Their data isn't stored in this browser: ${missing.join(", ")}`);
}

export async function importZipFlow(): Promise<void> {
  const file = await pickFile(".zip,application/zip");
  if (!file) return;
  try {
    const { project, skipped, assets } = await zipToProject(new Uint8Array(await file.arrayBuffer()), file.name.replace(/\.zip$/i, "") || "Imported", sha256Hex);
    await storeAssets(assets);
    if (project.files.length === 0) {
      await showAlert("Nothing to import", "The zip has no text files.");
      return;
    }
    const where = await pickSaveTarget(`Save "${project.title}" in`);
    if (!where) return;
    await useApp.getState().importProject(project, true, where);
    useApp.getState().openSidebarTab("explorer");
    if (skipped.length) {
      await showAlert("Some files were skipped", <>These aren't text or image files and can't be used here:<ul>{skipped.map((s) => <li key={s}><code>{s}</code></li>)}</ul></>);
    }
  } catch (e) {
    await showAlert("Import failed", `Couldn't read the zip: ${(e as Error).message}`);
  }
}

/** Ask for a target project (current one first). */
export async function pickProject(title: string): Promise<string | null> {
  const s = useApp.getState();
  const items = [...s.projects]
    .sort((a, b) => (a.id === s.mfp.id ? -1 : b.id === s.mfp.id ? 1 : a.title.localeCompare(b.title)))
    .map((m) => ({ value: m.id, label: m.title, detail: `${m.fileCount < 0 ? "folder" : `${m.fileCount} file${m.fileCount === 1 ? "" : "s"}`}${m.id === s.mfp.id ? " · open" : ""}`, current: m.id === s.mfp.id }));
  return showList(title, items);
}
