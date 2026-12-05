// Project flows: new / rename / delete / download / import / pick.

import { loadProjectAssets, sha256Hex, storeAssets } from "../../project/assets";
import { projectToZip, zipToProject } from "../../project/zip";
import { useApp, type NewProjectTarget } from "../../state/store";
import { downloadBytes, pickFile } from "../../utils/download";
import { sanitizeFilename } from "../../utils/sanitize";
import { showAlert, showConfirm, showList, showPrompt, showPromptChoice } from "../dialog";
import { Trans } from "react-i18next";
import { t } from "../../i18n";

// ── Project flows ─────────────────────────────────────────────────────────────

export async function newProjectFlow(): Promise<void> {
  const { value, text } = await showPromptChoice(
    t("projects.newTitle"),
    t("projects.newDefaultName"),
    [
      { value: "cancel", label: t("common.cancel") },
      { value: "python", label: t("files.kinds.python") },
      { value: "blocks", label: t("files.kinds.blocks"), kind: "primary" },
    ],
    "cancel",
    {
      body: <Trans i18nKey="projects.newBody" />,
      validate: (v) => (v.trim() ? null : t("files.nameEmpty")),
    },
  );
  if (value === "cancel") return;
  const where = await pickSaveTarget(t("projects.whereToSave", { name: text.trim() }));
  if (!where) return;
  try {
    await useApp.getState().createProject(text, value, where);
  } catch (e) {
    await showAlert(t("projects.createFailed"), (e as Error).message);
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
    { value: "\u0000local", label: s.guest ? t("settings.general.guestSession") : t("projects.thisBrowser"), detail: s.guest ? t("projects.goneOnClose") : t("projects.browserOnly") },
    ...workspaces.map((w) => ({ value: w.id, label: t("projects.workspaceNamed", { name: w.name }), detail: t("projects.newFolderInWorkspace") })),
  ]);
  if (choice === null) return null;
  return choice === "\u0000local" ? { kind: "local" } : { kind: "workspace", rootId: choice };
}

export async function renameProjectFlow(id: string): Promise<void> {
  const p = useApp.getState().projects.find((x) => x.id === id);
  if (!p) return;
  const title = await showPrompt(t("projects.renameTitle"), p.title, {
    body: <Trans i18nKey="projects.renameBody" />,
    validate: (v) => (v.trim() ? null : t("files.nameEmpty")),
  });
  if (title === null) return;
  const err = useApp.getState().renameProject(id, title);
  if (err) await showAlert(t("projects.renameFailed"), err);
}

export async function deleteProjectFlow(id: string): Promise<void> {
  const st = useApp.getState();
  const p = st.projects.find((x) => x.id === id);
  if (!p) return;
  const src = st.sourceOf(id);
  const root = "rootId" in src ? st.folderRoots.find((r) => r.id === src.rootId) : undefined;
  const body = src.kind === "workspace"
    ? <Trans i18nKey="projects.deleteWorkspaceBody" values={{ dir: src.dir, workspace: root?.name ?? "" }} />
    : src.kind === "folder"
      ? <Trans i18nKey="projects.removeFolderBody" values={{ folder: root?.name ?? "" }} />
      : src.kind === "memory"
        ? t("projects.deleteGuestBody")
        : t("projects.deleteBrowserBody");
  const ok = await showConfirm(src.kind === "folder" ? t("projects.removeTitle", { title: p.title }) : t("projects.deleteTitle", { title: p.title }), body,
    { confirmLabel: src.kind === "folder" ? t("projects.remove") : t("common.delete"), danger: src.kind !== "folder" });
  if (!ok) return;
  try {
    await useApp.getState().deleteProject(id);
  } catch (e) {
    await showAlert(t("projects.deleteFailed"), (e as Error).message);
  }
}

export async function downloadProjectZip(id: string): Promise<void> {
  let p;
  try {
    p = await useApp.getState().loadAnyProject(id);
  } catch (e) {
    await showAlert(t("projects.readFailed"), (e as Error).message);
    return;
  }
  if (!p) return;
  const assets = await loadProjectAssets(p.files).catch(() => new Map<string, Uint8Array>());
  const missing = p.files.filter((f) => f.asset && !assets.has(f.asset.hash)).map((f) => f.name);
  downloadBytes(projectToZip(p, assets), sanitizeFilename(p.title) + ".zip", "application/zip");
  if (missing.length) await showAlert(t("projects.filesLeftOut"), t("projects.filesLeftOutBody", { files: missing.join(", ") }));
}

export async function importZipFlow(): Promise<void> {
  const file = await pickFile(".zip,application/zip");
  if (!file) return;
  try {
    const { project, skipped, assets } = await zipToProject(new Uint8Array(await file.arrayBuffer()), file.name.replace(/\.zip$/i, "") || t("projects.importedName"), sha256Hex);
    await storeAssets(assets);
    if (project.files.length === 0) {
      await showAlert(t("projects.nothingToImport"), t("projects.zipNoText"));
      return;
    }
    const where = await pickSaveTarget(t("projects.saveIn", { title: project.title }));
    if (!where) return;
    await useApp.getState().importProject(project, true, where);
    useApp.getState().openSidebarTab("explorer");
    if (skipped.length) {
      await showAlert(t("projects.filesSkipped"), <>{t("projects.filesSkippedBody")}<ul>{skipped.map((s) => <li key={s}><code>{s}</code></li>)}</ul></>);
    }
  } catch (e) {
    await showAlert(t("projects.importFailed"), t("projects.zipReadFailed", { error: (e as Error).message }));
  }
}

/** Ask for a target project (current one first). */
export async function pickProject(title: string): Promise<string | null> {
  const s = useApp.getState();
  const items = [...s.projects]
    .sort((a, b) => (a.id === s.mfp.id ? -1 : b.id === s.mfp.id ? 1 : a.title.localeCompare(b.title)))
    .map((m) => ({ value: m.id, label: m.title, detail: `${m.fileCount < 0 ? t("projects.folder") : t("projects.fileCount", { count: m.fileCount })}${m.id === s.mfp.id ? t("projects.openSuffix") : ""}`, current: m.id === s.mfp.id }));
  return showList(title, items);
}
