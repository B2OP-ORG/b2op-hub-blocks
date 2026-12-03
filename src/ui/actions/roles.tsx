// Roles of multi-device projects ("Robot 1 runs a.py").

import { useApp } from "../../state/store";
import { newId } from "../../utils/id";
import { showList, showPrompt } from "../dialog";

/** Next free default role name ("Robot 1", "Robot 2", …). */
export function nextRoleName(): string {
  const names = new Set(useApp.getState().mfp.targets.map((t) => t.role));
  let i = 1;
  while (names.has(`Robot ${i}`)) i++;
  return `Robot ${i}`;
}

/** Ask for a role name and add a role running `entry`. Resolves to its id. */
export async function newRoleFlow(entry: string): Promise<string | null> {
  const st = useApp.getState();
  const name = await showPrompt("New role", nextRoleName(), {
    body: `A role is one hub of this project. It runs ${entry || "a file you pick"}.`,
    confirmLabel: "Add",
    validate: (v) => {
      const t = v.trim();
      if (!t) return "Enter a name.";
      return useApp.getState().mfp.targets.some((x) => x.role === t) ? "A role with this name exists." : null;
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
  const choice = await showList(`Which role runs ${entry}?`, [
    ...targets.map((t) => ({ value: t.id, label: t.role, detail: t.entry === entry ? "runs it already" : `now runs ${t.entry}`, current: t.entry === entry })),
    { value: "\u0000new", label: "New role…", detail: "Add another hub to this project" },
  ], targets.length ? undefined : "Roles let one project run different files on several hubs at once.");
  if (choice === null) return;
  if (choice === "\u0000new") { await newRoleFlow(entry); return; }
  st.setTargets(useApp.getState().mfp.targets.map((t) => (t.id === choice ? { ...t, entry } : t)));
}
