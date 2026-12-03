import { useSyncExternalStore } from "react";
import { Plus, Trash2 } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, useApp } from "../../state/store";
import { isRemoteFile } from "../../remote/layout";
import { isSceneFile } from "../../scene/project";
import { runnableKeys } from "../../run/runPlan";
import { newId } from "../../utils/id";
import { usePalette } from "../theme";
import { Modal, ModalActions, ModalTitle } from "../components/Modal";
import { Button } from "../components/Button";
import { IconButton } from "../components/IconButton";
import { Select } from "../components/Select";
import fieldStyles from "../components/Field.module.css";
import { nextRoleName } from "../actions/roles";
import { boardCapsVersion, knownBoards, onBoardCapsChange } from "../../device/boards";

/** Board options: known boards, plus `current` when this browser doesn't know it (set on another computer). */
function boardOptions(current: (string | undefined)[]): { modelName: string; label: string }[] {
  const out = knownBoards();
  for (const c of current) if (c && !out.some((b) => b.modelName === c)) out.push({ modelName: c, label: `${c} (unknown here)` });
  return out;
}

/**
 * Roles & board of the active project: the project's board (which blocks the
 * toolbox offers), and per role its name, the file it runs, its board and
 * (per browser) which hub plays it. No roles: Run starts main.py on the active hub.
 */
export function RolesDialog({ onClose }: { onClose: () => void }) {
  const p = usePalette();
  const mfp = useApp((s) => s.mfp);
  useApp((s) => s.roleBindings[s.mfp.id]);
  const bindings = useApp((s) => s.bindingsFor(s.mfp.id));
  // Flat strings: a shallow compare of fresh [key, label] pairs would never match (endless re-render).
  const hubKeys = useApp(useShallow((s) => { void s.devices; return runnableKeys(); }));
  const hubLabels = useApp(useShallow((s) => hubKeys.map((k) => deviceLabel(s, k))));
  const hubs = hubKeys.map((k, i) => [k, hubLabels[i] ?? k] as const);
  const labelOf = (k: string) => deviceLabel(useApp.getState(), k);
  const entries = mfp.files.filter((f) => f.name.endsWith(".py") && !isRemoteFile(f.name) && !isSceneFile(f)).map((f) => f.name);
  const st = useApp.getState();
  const setTargets = (t: typeof mfp.targets) => st.setTargets(t);
  const patch = (id: string, change: Partial<(typeof mfp.targets)[number]>) =>
    setTargets(mfp.targets.map((t) => (t.id === id ? { ...t, ...change } : t)));
  useSyncExternalStore(onBoardCapsChange, boardCapsVersion);
  const boards = boardOptions([mfp.settings.board, ...mfp.targets.map((t) => t.board)]);
  const setRoleBoard = (id: string, board: string) =>
    setTargets(mfp.targets.map((t) => {
      if (t.id !== id) return t;
      const next = { ...t };
      if (board) next.board = board;
      else delete next.board;
      return next;
    }));

  return (
    <Modal onClose={onClose} ariaLabel="Roles" cardStyle={{ padding: 20, width: 720, maxWidth: "94vw", maxHeight: "90vh", overflowY: "auto", boxSizing: "border-box" }}>
      <ModalTitle>Roles &amp; board of “{mfp.title}”</ModalTitle>
      <div style={{ display: "flex", alignItems: "center", gap: 10, marginBottom: 6 }}>
        <span style={{ fontSize: 12, fontWeight: 600 }}>Board</span>
        <Select grow value={mfp.settings.board ?? ""} aria-label="Project board"
          onChange={(v) => st.updateSettings({ board: v || undefined })}>
          <option value="">Automatic (the connected board type, else B2OP Hub)</option>
          {boards.map((b) => <option key={b.modelName} value={b.modelName}>{b.label}</option>)}
        </Select>
      </div>
      <div style={{ fontSize: 12, color: p.dimText, marginBottom: 16, lineHeight: 1.5 }}>
        The block toolbox shows only the blocks this board can run. A role can use another board for the file it runs.
      </div>
      <div style={{ fontSize: 12, color: p.dimText, marginBottom: 14, lineHeight: 1.5 }}>
        Each role is one hub running its own file. Run starts every role at once; all project files are uploaded to each hub.
        {mfp.targets.length === 0 && " Without roles, Run starts main.py on the active hub."}
        {" "}Which hub plays a role is remembered in this browser.
      </div>
      {mfp.targets.length > 0 && (
        <div style={{ display: "grid", gridTemplateColumns: "minmax(0, 1fr) minmax(0, 1fr) minmax(0, 1fr) minmax(0, 1.2fr) auto", columnGap: 8, rowGap: 8, alignItems: "center", fontSize: 12 }}>
          {["Role", "Runs", "Board", "Hub"].map((h) => (
            <span key={h} style={{ fontSize: 11, fontWeight: 700, letterSpacing: 0.4, textTransform: "uppercase", color: p.dimText }}>{h}</span>
          ))}
          <span />
          {mfp.targets.map((t) => {
            const bound = bindings[t.id];
            const boundConnected = bound && hubs.some(([k]) => k === bound);
            return [
              <input key={t.id + "n"} className={fieldStyles.input} style={{ fontSize: 12, padding: "5px 8px", borderRadius: 6 }} value={t.role} aria-label="Role name"
                onChange={(e) => patch(t.id, { role: e.target.value })}
                onBlur={(e) => { if (!e.target.value.trim()) patch(t.id, { role: nextRoleName() }); }} />,
              <Select key={t.id + "e"} grow value={t.entry} aria-label="File the role runs" warn={!entries.includes(t.entry)}
                title={entries.includes(t.entry) ? t.entry : "This file isn't in the project"} onChange={(v) => patch(t.id, { entry: v })}>
                {!entries.includes(t.entry) && <option value={t.entry}>{t.entry || "(pick a file)"} (missing)</option>}
                {entries.map((n) => <option key={n} value={n}>{n}</option>)}
              </Select>,
              <Select key={t.id + "b"} grow value={t.board ?? ""} aria-label="Board of the role"
                onChange={(v) => setRoleBoard(t.id, v)}>
                <option value="">Project board</option>
                {boards.map((b) => <option key={b.modelName} value={b.modelName}>{b.label}</option>)}
              </Select>,
              <Select key={t.id + "h"} grow value={bound ?? ""} aria-label="Hub playing the role"
                onChange={(v) => st.bindRole(mfp.id, t.id, v || null)}>
                <option value="">Ask when running</option>
                {bound && !boundConnected && <option value={bound}>{labelOf(bound)} (not connected)</option>}
                {hubs.map(([k, label]) => <option key={k} value={k}>{label}</option>)}
              </Select>,
              <IconButton key={t.id + "d"} title={`Delete role ${t.role}`} onClick={() => { st.bindRole(mfp.id, t.id, null); setTargets(mfp.targets.filter((x) => x.id !== t.id)); }}>
                <Trash2 size={13} />
              </IconButton>,
            ];
          })}
        </div>
      )}
      <div style={{ marginTop: mfp.targets.length ? 12 : 0, marginBottom: 18 }}>
        <Button size="sm" icon={<Plus size={13} />}
          onClick={() => setTargets([...mfp.targets, { id: newId(), role: nextRoleName(), entry: entries.includes("main.py") && mfp.targets.length === 0 ? "main.py" : (entries[0] ?? "") }])}>
          Add role
        </Button>
      </div>
      <ModalActions>
        <Button variant="primary" onClick={onClose}>Done</Button>
      </ModalActions>
    </Modal>
  );
}
