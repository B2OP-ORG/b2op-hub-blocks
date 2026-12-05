// Which device runs which file when the user presses Run.
//
// A project with roles ("Robot 1: a.py", "Robot 2: b.py") runs every role on
// the device bound to it (per-browser binding); a role without a connected
// device asks for one. A project without roles runs main.py on the active
// device.

import { useApp, deviceLabel, sessionList } from "../state/store";
import type { MultiFileProject, ProjectTarget } from "../project/format";
import { t as tr } from "../i18n";

export interface PlanItem {
  deviceKey: string;
  /** Project path of the file to run. */
  entry: string;
  /** Role this item comes from (none: plain run). */
  roleId?: string;
}

/** Asks the user to pick a device for a role; null = cancelled. Registered by the UI. */
export type DevicePicker = (opts: { title: string; body: string; choices: { key: string; label: string }[]; remember: boolean }) =>
  Promise<{ key: string; remember: boolean } | null>;

type Notice = (title: string, body: string) => Promise<void>;

let picker: DevicePicker = async () => null;
let notice: Notice = async () => {};

export function setRunPlanUi(p: DevicePicker, n: Notice): void {
  picker = p;
  notice = n;
}

/** Connected devices that can run programs. */
export function runnableKeys(): string[] {
  return sessionList(useApp.getState()).filter((d) => d.handle.program).map((d) => d.key);
}

/** The device a role is bound to, if it is connected and can run programs. */
export function boundDevice(projectId: string, t: ProjectTarget): string | null {
  const s = useApp.getState();
  const key = s.bindingsFor(projectId)[t.id];
  return key && s.devices[key]?.handle.program ? key : null;
}

/** Roles of a project that `deviceKey` is bound to. */
export function rolesOf(projectId: string, deviceKey: string): string[] {
  const b = useApp.getState().bindingsFor(projectId);
  return Object.keys(b).filter((r) => b[r] === deviceKey);
}

/** The default single target: the active device, else the only connected one. */
export function defaultDevice(): string | null {
  const s = useApp.getState();
  const active = s.activeDeviceKey;
  if (active && s.devices[active]?.handle.program) return active;
  const keys = runnableKeys();
  return keys.length === 1 ? keys[0] : null;
}

/**
 * Resolve what Run does for a project. Asks for devices of unbound roles.
 * Resolves to null (after telling the user why) when it can't run.
 */
export async function resolveRunPlan(p: MultiFileProject): Promise<PlanItem[] | null> {
  if (runnableKeys().length === 0) {
    await notice(tr("storage.noHubTitle"), tr("storage.noHubBody"));
    return null;
  }
  if (p.targets.length === 0) {
    if (!p.files.some((f) => f.name === "main.py")) {
      await notice(tr("runs.noMainTitle"), tr("runs.noMainBody", { project: p.title }));
      return null;
    }
    const key = defaultDevice() ?? await pick(p, null, []);
    return key ? [{ deviceKey: key, entry: "main.py" }] : null;
  }

  const plan: PlanItem[] = [];
  for (const t of p.targets) {
    if (!p.files.some((f) => f.name === t.entry)) {
      await notice(tr("runs.missingRoleFile"), tr("runs.missingRoleFileBody", { role: t.role, file: t.entry || tr("runs.noFile") }));
      return null;
    }
    const used = plan.map((x) => x.deviceKey);
    let key = boundDevice(p.id, t);
    if (key && used.includes(key)) key = null; // two roles on one device: ask
    key ??= await pick(p, t, used);
    if (!key) return null;
    plan.push({ deviceKey: key, entry: t.entry, roleId: t.id });
  }
  return plan;
}

/** Ask which device should run a role (or the project), excluding `used`. */
async function pick(p: MultiFileProject, t: ProjectTarget | null, used: string[]): Promise<string | null> {
  const s = useApp.getState();
  const choices = runnableKeys().filter((k) => !used.includes(k)).map((k) => ({ key: k, label: deviceLabel(s, k) }));
  if (choices.length === 0) {
    await notice(tr("runs.notEnoughHubs"), t
      ? tr("runs.roleNeedsHub", { role: t.role })
      : tr("storage.noHubBody"));
    return null;
  }
  const r = await picker({
    title: t ? tr("runs.whichHub", { role: t.role }) : tr("runs.runOn", { project: p.title }),
    body: t ? tr("runs.pickHubFor", { file: t.entry }) : tr("runs.pickHub"),
    choices,
    remember: !!t,
  });
  if (!r) return null;
  if (t && r.remember) s.bindRole(p.id, t.id, r.key);
  if (!t) s.setActiveDevice(r.key);
  return r.key;
}
