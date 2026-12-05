// Python ↔ Blocks switching for the active file, with the confirmation dialogs.

import { Code2, Layers } from "lucide-react";
import { useApp } from "../../state/store";
import { fileMode, splitBlocksHeader, withBlocksHeader, type ProjectFile } from "../../project/format";
import { isSceneFile } from "../../scene/project";
import { checkTranslation, emptyWorkspace, pythonFromWorkspace, samePython } from "../../codegen/translate";
import { showChoice, showConfirm } from "../dialog";
import { Callout } from "../components/Callout";
import type { MenuItem } from "../components/menuStore";
import { Trans } from "react-i18next";
import { t } from "../../i18n";

let switching = false;

/** A .py file (not a scene) that can flip between Blocks and Python. */
export function canSwitchFileMode(file: ProjectFile): boolean {
  return /\.py$/i.test(file.name) && !isSceneFile(file) && !file.asset;
}

/** Context-menu entry switching `file` to the other mode, or `false` when it can't switch. */
export function fileModeMenuItem(file: ProjectFile): MenuItem | false {
  if (!canSwitchFileMode(file)) return false;
  return fileMode(file) === "blocks"
    ? { label: t("modeSwitch.toPython"), icon: <Code2 size={13} />, onSelect: () => void switchFileMode(file.id) }
    : { label: t("modeSwitch.toBlocks"), icon: <Layers size={13} />, onSelect: () => void switchFileMode(file.id) };
}

/** Switch a file between Blocks and Python. Opens it first so the result is visible. */
export async function switchFileMode(fileId: string): Promise<void> {
  if (switching) return;
  switching = true;
  try {
    const s = useApp.getState();
    const file = s.mfp.files.find((f) => f.id === fileId);
    if (!file || !canSwitchFileMode(file)) return;
    if (s.activeFileId !== fileId || s.activeExtraTab) s.openFile(fileId);
    if (fileMode(file) === "blocks") await blocksToPython(file.id, file.content);
    else await pythonToBlocksSwitch(file.id, file.content);
  } finally {
    switching = false;
  }
}

async function blocksToPython(fileId: string, content: string): Promise<void> {
  const { body } = splitBlocksHeader(content);
  const check = await checkTranslation(body);
  if (check.hasRaw || !check.roundTripOk) {
    const choice = await showChoice(
      t("modeSwitch.toPythonTitle"),
      <Callout kind="warn">
        <Trans i18nKey="modeSwitch.lossyIntro" />
        <ul style={{ marginTop: 6, marginBottom: 0, paddingLeft: 18 }}>
          {check.hasRaw && <li>{t("modeSwitch.lossyRaw")}</li>}
          {!check.roundTripOk && <li>{t("modeSwitch.lossyRoundTrip")}</li>}
        </ul>
        <p style={{ marginTop: 8, marginBottom: 0 }}>{t("modeSwitch.savedBlocksKept")}</p>
      </Callout>,
      [{ value: "cancel", label: t("common.cancel") }, { value: "go", label: t("modeSwitch.switchAnyway"), kind: "primary" }],
      "cancel",
    );
    if (choice !== "go") return;
  }
  // Keep the header so the blocks can be restored later.
  useApp.getState().setFileMode(fileId, "python", content);
}

async function pythonToBlocksSwitch(fileId: string, content: string): Promise<void> {
  const { workspace: saved, body } = splitBlocksHeader(content);
  const set = (ws: unknown, python: string) => useApp.getState().setFileMode(fileId, "blocks", withBlocksHeader(ws, python));

  if (saved === null) {
    const check = await checkTranslation(body);
    if (!check.hasRaw && check.roundTripOk) { set(check.workspace, check.regen); return; }
    const choice = await showChoice(
      t("modeSwitch.toBlocksTitle"),
      <>
        <p style={{ marginTop: 0 }}>{t("modeSwitch.notFullyTranslatable")}</p>
        {check.hasRaw && <Callout kind="warn">{t("modeSwitch.rawStays")}</Callout>}
        {!check.roundTripOk && <Callout kind="warn"><Trans i18nKey="modeSwitch.roundTripFailed" /></Callout>}
        <ul style={{ paddingLeft: 18, marginBottom: 0 }}>
          <li><Trans i18nKey="modeSwitch.bestEffortExplain" /></li>
          <li><Trans i18nKey="modeSwitch.discardExplain" /></li>
        </ul>
      </>,
      [
        { value: "cancel", label: t("common.cancel") },
        { value: "discard", label: t("modeSwitch.discard"), kind: "danger" },
        { value: "best", label: t("modeSwitch.bestEffort"), kind: "primary" },
      ],
      "cancel",
    );
    if (choice === "best") set(check.workspace, check.regen);
    else if (choice === "discard" && await confirmDiscard()) set(emptyWorkspace(), "");
    return;
  }

  // The file carries saved blocks: offer to load them or regenerate from the Python.
  const [savedPython, gen] = await Promise.all([pythonFromWorkspace(saved), checkTranslation(body)]);
  const pythonEdited = !samePython(savedPython, body);
  // Nothing to decide: the saved blocks are the Python, and it translates back cleanly.
  if (!pythonEdited && gen.roundTripOk) { set(saved, savedPython); return; }
  const choice = await showChoice(
    t("modeSwitch.toBlocks"),
    <>
      <p style={{ marginTop: 0 }}>{t("modeSwitch.hasSavedBlocks")}</p>

      <div style={{ fontWeight: 700, marginTop: 10 }}>{t("modeSwitch.loadSaved")}</div>
      {pythonEdited
        ? <Callout kind="warn"><Trans i18nKey="modeSwitch.pythonEdited" /></Callout>
        : <Callout kind="ok">{t("modeSwitch.savedMatches")}</Callout>}

      <div style={{ fontWeight: 700, marginTop: 10 }}>{t("modeSwitch.generateHeading")}</div>
      {gen.hasRaw && <Callout kind="warn">{t("modeSwitch.rawStays")}</Callout>}
      {!gen.roundTripOk && <Callout kind="warn"><Trans i18nKey="modeSwitch.roundTripMismatch" /></Callout>}
      {!gen.hasRaw && gen.roundTripOk && <Callout kind="ok">{t("modeSwitch.translatesCleanly")}</Callout>}

      <div style={{ fontWeight: 700, marginTop: 10 }}>{t("modeSwitch.discard")}</div>
      <div style={{ fontSize: 13, opacity: 0.85 }}>{t("modeSwitch.discardAllExplain")}</div>
    </>,
    [
      { value: "cancel", label: t("common.cancel") },
      { value: "discard", label: t("modeSwitch.discard"), kind: "danger" },
      { value: "generate", label: t("modeSwitch.generate") },
      { value: "load", label: t("modeSwitch.loadSaved"), kind: "primary" },
    ],
    "cancel",
  );
  if (choice === "load") set(saved, savedPython);
  else if (choice === "generate") set(gen.workspace, gen.regen);
  else if (choice === "discard" && await confirmDiscard()) set(emptyWorkspace(), "");
}

function confirmDiscard(): Promise<boolean> {
  return showConfirm(
    t("modeSwitch.discardTitle"),
    t("modeSwitch.discardBody"),
    { confirmLabel: t("modeSwitch.discard"), danger: true },
  );
}
