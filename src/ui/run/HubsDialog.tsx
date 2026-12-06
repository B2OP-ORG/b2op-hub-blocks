import { useSyncExternalStore } from "react";
import { Trash2 } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, useApp } from "../../state/store";
import { runnableKeys } from "../../run/runPlan";
import { bindingOf, chipIdOfKey, keyOfChip } from "../../project/hubBindings";
import { usePalette } from "../theme";
import { Modal, ModalActions, ModalTitle } from "../components/Modal";
import { Button } from "../components/Button";
import { IconButton } from "../components/IconButton";
import { Select } from "../components/Select";
import { SectionTitle } from "../components/SectionTitle";
import { bindDevice, hubName, runnableEntries } from "../actions/hubs";
import { boardCapsVersion, knownBoards, onBoardCapsChange } from "../../device/boards";
import { t as tr } from "../../i18n";

/** Board options: known boards, plus `current` when this browser doesn't know it (set on another computer). */
function boardOptions(current: (string | undefined)[]): { modelName: string; label: string }[] {
  const out = knownBoards();
  for (const c of current) if (c && !out.some((b) => b.modelName === c)) out.push({ modelName: c, label: tr("hubsDialog.unknownBoard", { board: c }) });
  return out;
}

const NONE = "\u0000none";

/**
 * Hubs & device dialog of the active project: the project's board (which blocks the
 * toolbox offers), which file each hub runs (bound hubs, then connected
 * unbound ones), and per-file board overrides.
 */
export function HubsDialog({ onClose }: { onClose: () => void }) {
  const p = usePalette();
  const mfp = useApp((s) => s.mfp);
  const st = useApp.getState();
  // Flat strings: a shallow compare of fresh objects would never match (endless re-render).
  const connectedChips = useApp(useShallow((s) => { void s.devices; return runnableKeys().map(chipIdOfKey).filter((c): c is string => !!c); }));
  // Bound hubs first, then connected hubs not in the project yet.
  const rows = [...mfp.hubs.map((h) => h.chipId), ...connectedChips.filter((c) => !bindingOf(mfp, c))];
  const names = useApp(useShallow((s) => {
    void s.devices; void s.knownDevices;
    return rows.map((c) => (s.devices[keyOfChip(c)] ? deviceLabel(s, keyOfChip(c)) : hubName(c)));
  }));
  const entries = runnableEntries(mfp);
  useSyncExternalStore(onBoardCapsChange, boardCapsVersion);
  const fileBoards = mfp.settings.fileBoards ?? {};
  const boards = boardOptions([mfp.settings.board, ...Object.values(fileBoards)]);
  const setFileBoard = (file: string, board: string) => {
    const next = { ...fileBoards };
    if (board) next[file] = board;
    else delete next[file];
    st.updateSettings({ fileBoards: Object.keys(next).length ? next : undefined });
  };
  const setEntry = (chipId: string, v: string) => {
    const entry = v === NONE ? null : v;
    if (useApp.getState().devices[keyOfChip(chipId)]) bindDevice(keyOfChip(chipId), entry);
    else useApp.getState().bindHub(chipId, entry);
  };
  const grid = (cols: string): React.CSSProperties => ({ display: "grid", gridTemplateColumns: cols, columnGap: 8, rowGap: 8, alignItems: "center", fontSize: 12 });
  const head = (h: string) => <span key={h} style={{ fontSize: 11, fontWeight: 700, letterSpacing: 0.4, textTransform: "uppercase", color: p.dimText }}>{h}</span>;
  const files = [...new Set([...entries, ...Object.keys(fileBoards)])];

  return (
    <Modal onClose={onClose} ariaLabel={tr("hubsDialog.title")} cardStyle={{ padding: 20, width: 640, maxWidth: "94vw", maxHeight: "90vh", overflowY: "auto", boxSizing: "border-box" }}>
      <ModalTitle>{tr("hubsDialog.heading", { project: mfp.title })}</ModalTitle>

      <div style={{ fontSize: 12, color: p.dimText, marginBottom: 12, lineHeight: 1.5 }}>
        {tr(mfp.hubs.length === 0 ? "hubsDialog.hubsNoteEmpty" : "hubsDialog.hubsNote")}
      </div>
      {rows.length > 0 && (
        <div style={{ ...grid("minmax(0, 1fr) minmax(0, 1.3fr) auto auto"), marginBottom: 18 }}>
          {head(tr("hubsDialog.colHub"))}{head(tr("hubsDialog.colRuns"))}{head(tr("hubsDialog.colStatus"))}<span />
          {rows.map((chipId, i) => {
            const b = bindingOf(mfp, chipId);
            const connected = connectedChips.includes(chipId);
            const name = names[i] ?? chipId;
            return [
              <span key={chipId + "n"} style={{ fontWeight: 600, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }} title={chipId}>{name}</span>,
              <Select key={chipId + "e"} grow value={b?.entry ?? NONE} aria-label={tr("hubs.hubFileAria", { hub: name })}
                warn={!!b && !entries.includes(b.entry)} onChange={(v) => setEntry(chipId, v)}>
                <option value={NONE}>{tr("hubsDialog.notInProject")}</option>
                {b && !entries.includes(b.entry) && <option value={b.entry}>{tr("hubs.missingFile", { file: b.entry })}</option>}
                {entries.map((n) => <option key={n} value={n}>{n}</option>)}
              </Select>,
              <span key={chipId + "s"} style={{ color: connected ? p.text : p.dimText, whiteSpace: "nowrap" }}>
                {connected ? tr("hubsDialog.connected") : tr("hubsDialog.notConnected")}
              </span>,
              b ? (
                <IconButton key={chipId + "d"} title={tr("hubsDialog.removeHub", { hub: name })} onClick={() => setEntry(chipId, NONE)}>
                  <Trash2 size={13} />
                </IconButton>
              ) : <span key={chipId + "d"} />,
            ];
          })}
        </div>
      )}

      <div style={{ display: "flex", alignItems: "center", gap: 10, marginBottom: 6 }}>
        <span style={{ fontSize: 12, fontWeight: 600 }}>{tr("hubsDialog.board")}</span>
        <Select grow value={mfp.settings.board ?? ""} aria-label={tr("hubsDialog.projectBoard")}
          onChange={(v) => st.updateSettings({ board: v || undefined })}>
          <option value="">{tr("hubsDialog.boardAuto")}</option>
          {boards.map((b) => <option key={b.modelName} value={b.modelName}>{b.label}</option>)}
        </Select>
      </div>
      <div style={{ fontSize: 12, color: p.dimText, marginBottom: 16, lineHeight: 1.5 }}>
        {tr("hubsDialog.boardNote")}
      </div>

      {files.length > 1 && (
        <>
          <SectionTitle>{tr("hubsDialog.fileBoards")}</SectionTitle>
          <div style={{ fontSize: 12, color: p.dimText, margin: "4px 0 10px", lineHeight: 1.5 }}>{tr("hubsDialog.fileBoardsNote")}</div>
          <div style={{ ...grid("minmax(0, 1fr) minmax(0, 1.3fr)"), marginBottom: 18 }}>
            {files.map((f) => [
              <span key={f + "n"} style={{ overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }} title={f}>{f}</span>,
              <Select key={f + "b"} grow value={fileBoards[f] ?? ""} aria-label={tr("hubsDialog.fileBoardAria", { file: f })}
                onChange={(v) => setFileBoard(f, v)}>
                <option value="">{tr("hubsDialog.projectBoard")}</option>
                {boards.map((b) => <option key={b.modelName} value={b.modelName}>{b.label}</option>)}
              </Select>,
            ])}
          </div>
        </>
      )}

      <ModalActions>
        <Button variant="primary" onClick={onClose}>{tr("common.done")}</Button>
      </ModalActions>
    </Modal>
  );
}
