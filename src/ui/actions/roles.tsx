// Roles of multi-device projects ("Robot 1 runs a.py").

import { useApp } from "../../state/store";
import { newId } from "../../utils/id";
import { showList, showPrompt } from "../dialog";
import { t as tr } from "../../i18n";

/** Next free default role name ("Robot 1", "Robot 2", …). */
export function nextRoleName(): string {
  const names = new Set(useApp.getState().mfp.targets.map((t) => t.role));
  let i = 1;
  while (names.has(tr("roles.defaultName", { n: i }))) i++;
  return tr("roles.defaultName", { n: i });
}

/** Ask for a role name and add a role running `entry`. Resolves to its id. */
export async function newRoleFlow(entry: string): Promise<string | null> {
  const st = useApp.getState();
  const name = await showPrompt(tr("roles.newTitle"), nextRoleName(), {
    body: entry ? tr("roles.newBody", { entry }) : tr("roles.newBodyPick"),
    confirmLabel: tr("roles.add"),
    validate: (v) => {
      const t = v.trim();
      if (!t) return tr("devices.enterName");
      return useApp.getState().mfp.targets.some((x) => x.role === t) ? tr("roles.exists") : null;
    },
  });
  if (!name) return null;
  const id = newId();
  st.setTargets([...useApp.getState().mfp.targets, { id, role: name.trim(), entry }]);
  return id;
}

/** Make a file the entry of an existing role, or of a new one. */
export async function assignFileToRoleFlow(entry: string): Promise<void> {
  const st = useApp.getState();
  const targets = st.mfp.targets;
  const choice = await showList(tr("roles.whichRuns", { entry }), [
    ...targets.map((t) => ({ value: t.id, label: t.role, detail: t.entry === entry ? tr("roles.runsAlready") : tr("roles.nowRuns", { entry: t.entry }), current: t.entry === entry })),
    { value: "\u0000new", label: tr("roles.newRole"), detail: tr("roles.newRoleDetail") },
  ], targets.length ? undefined : tr("roles.explain"));
  if (choice === null) return;
  if (choice === "\u0000new") { await newRoleFlow(entry); return; }
  st.setTargets(useApp.getState().mfp.targets.map((t) => (t.id === choice ? { ...t, entry } : t)));
}
