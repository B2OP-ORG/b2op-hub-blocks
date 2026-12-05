// Helpers shared by the action flows: text decoding, name checks, adding files with a collision prompt.

import { putAsset } from "../../project/assets";
import { type FileMode, binaryTypeOf, getBlocksWorkspace } from "../../project/format";
import { normalizeRelPath } from "../../project/paths";
import { type NewFileInput, useApp } from "../../state/store";
import { showChoice } from "../dialog";
import { t } from "../../i18n";

// ── Small helpers ──────────────────────────────────────────────────────────────

export function decodeText(bytes: Uint8Array): string | null {
  try {
    return new TextDecoder("utf-8", { fatal: true }).decode(bytes);
  } catch {
    return null;
  }
}

/** Project file for raw bytes: images go to the asset store, UTF-8 text stays text; null = neither. */
export async function fileInputFromBytes(name: string, bytes: Uint8Array): Promise<NewFileInput | null> {
  const type = binaryTypeOf(name);
  if (type) return { name, content: "", asset: { hash: await putAsset(bytes), type, size: bytes.length } };
  const text = decodeText(bytes);
  return text === null ? null : { name, content: text, mode: modeFor(text) };
}

export function modeFor(content: string): FileMode | undefined {
  return getBlocksWorkspace({ content }) !== null ? "blocks" : undefined;
}

/** Validator for project-relative names typed by the user. */
export function validateRelName(v: string): string | null {
  if (!v.trim()) return t("files.nameEmpty");
  if (!normalizeRelPath(v)) return t("files.nameInvalid");
  return null;
}

/**
 * Ask how to handle files that already exist in the target project.
 * Returns true = overwrite, false = keep both (rename), null = cancel.
 */
async function resolveCollisions(projectId: string, names: string[]): Promise<boolean | null> {
  const p = await useApp.getState().loadAnyProject(projectId).catch(() => null);
  if (!p) return null;
  const existing = names.filter((n) => p.files.some((f) => f.name.toLowerCase() === n.toLowerCase()));
  if (existing.length === 0) return false;
  const choice = await showChoice(
    t("files.existsTitle", { count: existing.length }),
    <>
      <p style={{ marginTop: 0 }}>{t("files.existsBody", { project: p.title })}</p>
      <ul style={{ paddingLeft: 18, margin: 0, maxHeight: 160, overflowY: "auto" }}>
        {existing.map((n) => <li key={n}><code>{n}</code></li>)}
      </ul>
    </>,
    [
      { value: "cancel", label: t("common.cancel") },
      { value: "rename", label: t("files.keepBoth") },
      { value: "overwrite", label: t("files.replace"), kind: "danger" },
    ],
    "cancel",
  );
  return choice === "cancel" ? null : choice === "overwrite";
}

/** Add files to a project after resolving name collisions. Returns ids or null if cancelled. */
export async function addFilesWithPrompt(projectId: string, files: NewFileInput[]): Promise<string[] | null> {
  const overwrite = await resolveCollisions(projectId, files.map((f) => normalizeRelPath(f.name) ?? f.name));
  if (overwrite === null) return null;
  return useApp.getState().addFilesToProject(projectId, files, overwrite);
}
