// Which device runs which file when the user presses Run.
//
// A project binds hubs to files ("Rex runs a.py", MultiFileProject.hubs). Run
// starts every connected bound hub on its file. When no bound hub is
// connected, it runs main.py on the active device (asking which one when
// several are connected and none is active).

import { useApp, deviceLabel, sessionList } from "../state/store";
import type { MultiFileProject } from "../project/format";
import { bindingOf, chipIdOfKey } from "../project/hubBindings";
import { t as tr } from "../i18n";

export interface PlanItem {
  deviceKey: string;
  /** Project path of the file to run. */
  entry: string;
}

/** Asks the user to pick a device; null = cancelled. Registered by the UI. */
export type DevicePicker = (opts: { title: string; body: string; choices: { key: string; label: string }[] }) => Promise<string | null>;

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

/** The file `deviceKey` is bound to in `p`, if any. */
export function boundEntry(p: Pick<MultiFileProject, "hubs">, deviceKey: string): string | undefined {
  return bindingOf(p, chipIdOfKey(deviceKey))?.entry;
}

/** Connected devices that can run programs and are bound to a file of `p`. */
export function boundConnected(p: Pick<MultiFileProject, "hubs">): string[] {
  return runnableKeys().filter((k) => boundEntry(p, k) !== undefined);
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
 * Resolve what Run does for a project. Resolves to null (after telling the
 * user why) when it can't run.
 */
export async function resolveRunPlan(p: MultiFileProject): Promise<PlanItem[] | null> {
  if (runnableKeys().length === 0) {
    await notice(tr("storage.noHubTitle"), tr("storage.noHubBody"));
    return null;
  }
  const bound = boundConnected(p);
  if (bound.length) {
    const plan: PlanItem[] = [];
    for (const key of bound) {
      const entry = boundEntry(p, key)!;
      if (!p.files.some((f) => f.name === entry)) {
        await notice(tr("runs.missingHubFile"), tr("runs.missingHubFileBody", { hub: deviceLabel(useApp.getState(), key), file: entry || tr("runs.noFile") }));
        return null;
      }
      plan.push({ deviceKey: key, entry });
    }
    return plan;
  }
  if (!p.files.some((f) => f.name === "main.py")) {
    await notice(tr("runs.noMainTitle"), tr("runs.noMainBody", { project: p.title }));
    return null;
  }
  const key = defaultDevice() ?? await pick(p);
  return key ? [{ deviceKey: key, entry: "main.py" }] : null;
}

/** Ask which device should run the project's main.py (it becomes the active one). */
async function pick(p: MultiFileProject): Promise<string | null> {
  const s = useApp.getState();
  const choices = runnableKeys().map((k) => ({ key: k, label: deviceLabel(s, k) }));
  const key = await picker({ title: tr("runs.runOn", { project: p.title }), body: tr("runs.pickHub"), choices });
  if (key) s.setActiveDevice(key);
  return key;
}
