// Remote controller run mode, one session per device. Follows each device's
// program state: whenever a program runs, the project's controllers that apply
// to that device (layouts bound to the file it runs, or to every device) are live for
// it; when it ends, they go back to edit mode. Each device has its own control
// values and program messages. Lives outside React so values keep streaming
// while the user looks at other tabs.
//
// Controls and program messages share one id space on the hub. The program
// may set a control (remote.send with the control's id): the hub sends that
// SET up and the control here takes the value (the slider moves), which the
// periodic refresh then keeps sending.
//
// Start (editor runs a program): before RUN, DEFINE every control of the
// project's layouts + SET the start values (acknowledged), so the program sees
// them from its first line. A program started some other way (hub menu, a
// program already running on connect) gets the same DEFINE + SET as soon as it
// is seen running. While running, changed controls are sent as NO_ACK SETs
// (sliders / joysticks merged per animation frame) and every value is resent
// every REFRESH_MS: that repairs SETs the hub dropped as reordered and keeps
// remote.age_ms() fresh. End (program ended / stopped / hub gone): CLEAR the
// controls. A reload keeps the session (and the control values) across the
// stop and restart instead of going back to edit mode in between.

import { create } from "zustand";
import { useApp } from "../state/store";
import { entryFor, isReloading, lastRunOf, setBeforeRunHook, setReloadEndHook, type RunTarget } from "../run/deviceSync";
import { remoteDefault, type RemoteEvent, type RemoteType, type RemoteValue } from "../device/protocol";
import { initialValue, isRemoteFile, layoutAppliesTo, symbolConflicts, tryParseLayout, widgetSymbols, type RemoteSymbol } from "./layout";
import { t } from "../i18n";
import { setLiveRemoteBridge } from "../run/live/liveRun";

export const REFRESH_MS = 250;

export interface ProgramMessage { name: string; type: RemoteType; value: RemoteValue; }

export interface DeviceRemote {
  /** idle = edit mode; otherwise a program runs and the controllers are live. */
  phase: "idle" | "starting" | "running";
  /** Control name → current value. */
  values: Record<string, RemoteValue>;
  /** Program messages from the hub by message id (shown by indicators, matched by name). */
  messages: Record<number, ProgramMessage>;
  /** Layout files live for this device. */
  layouts: string[];
}

interface SessionState {
  /** Device key → its remote session (absent = idle, no messages). */
  devices: Record<string, DeviceRemote>;
}

const IDLE: DeviceRemote = { phase: "idle", values: {}, messages: {}, layouts: [] };

export const useRemoteSession = create<SessionState>(() => ({ devices: {} }));

/** A device's remote session (idle when it has none). */
export function remoteOf(s: SessionState, key: string): DeviceRemote {
  return s.devices[key] ?? IDLE;
}

function patchRemote(key: string, fn: (d: DeviceRemote) => Partial<DeviceRemote> | null): void {
  useRemoteSession.setState((s) => {
    const cur = s.devices[key] ?? IDLE;
    const p = fn(cur);
    return p ? { devices: { ...s.devices, [key]: { ...cur, ...p } } } : s;
  });
}

/** Value of the program message called `name`, if the program sent one. */
export function messageByName(messages: Record<number, ProgramMessage>, name: string): ProgramMessage | undefined {
  for (const m of Object.values(messages)) if (m.name === name) return m;
  return undefined;
}

// ── Per-device runtime ───────────────────────────────────────────────────────

interface Runtime {
  controls: Map<string, RemoteSymbol>;
  pending: Set<string>;
  frame: number | null;
  refresh: ReturnType<typeof setInterval> | null;
  /** Bumped by every start / end, so a slow start that was overtaken drops its result. */
  generation: number;
  /** The before-run hook already set up (or skipped) this run: don't attach late. */
  prepared: boolean;
}

const runtimes = new Map<string, Runtime>();

function rt(key: string): Runtime {
  let r = runtimes.get(key);
  if (!r) {
    r = { controls: new Map(), pending: new Set(), frame: null, refresh: null, generation: 0, prepared: false };
    runtimes.set(key, r);
  }
  return r;
}

// ── Program messages + program-set controls (hub → host) ─────────────────────

/** Live control (run mode) with protocol id `id` on a device. */
function controlById(key: string, id: number): RemoteSymbol | undefined {
  if (remoteOf(useRemoteSession.getState(), key).phase === "idle") return undefined;
  for (const c of rt(key).controls.values()) if (c.id === id) return c;
  return undefined;
}

/** Remote events of one device: keep its message table (and program-set controls) in sync. */
export function applyRemoteEvent(key: string, ev: RemoteEvent): void {
  patchRemote(key, (s) => {
    const messages = { ...s.messages };
    if (ev.op === "define") {
      for (const d of ev.defs) messages[d.id] = { name: d.name, type: d.type, value: remoteDefault(d.type) };
    } else if (ev.op === "set") {
      let values: Record<string, RemoteValue> | null = null;
      for (const v of ev.values) {
        const c = controlById(key, v.id);
        if (c) (values ??= { ...s.values })[c.name] = v.value;
        else if (messages[v.id]) messages[v.id] = { ...messages[v.id], value: v.value };
      }
      return values ? { messages, values } : { messages };
    } else if (ev.ids.length === 0) {
      return { messages: {} };
    } else {
      for (const id of ev.ids) delete messages[id];
    }
    return { messages };
  });
}

// ── Run mode ─────────────────────────────────────────────────────────────────

function remoteFacet(key: string) {
  return useApp.getState().devices[key]?.handle.remote;
}

function entriesFor(key: string, names: Iterable<string>) {
  const values = remoteOf(useRemoteSession.getState(), key).values;
  const controls = rt(key).controls;
  const out = [];
  for (const n of names) {
    const s = controls.get(n);
    if (s) out.push({ id: s.id, type: s.type, value: values[n] ?? remoteDefault(s.type) });
  }
  return out;
}

function send(key: string, names: Iterable<string>): void {
  const remote = remoteFacet(key);
  const entries = entriesFor(key, names);
  if (!remote || !entries.length) return;
  remote.set(entries).catch((e) => console.warn("[remote] SET failed", e));
}

function flush(key: string): void {
  const r = rt(key);
  if (r.frame !== null) { cancelAnimationFrame(r.frame); r.frame = null; }
  if (!r.pending.size) return;
  const names = [...r.pending];
  r.pending.clear();
  send(key, names);
}

/**
 * Set a control's value on a device in run mode. `merge` (sliders, joysticks)
 * sends once per animation frame; otherwise it goes out now (a button press +
 * release in the same frame must both reach the hub).
 */
export function setControl(key: string, name: string, value: RemoteValue, merge = false): void {
  const s = remoteOf(useRemoteSession.getState(), key);
  if (s.phase === "idle") return;
  if (s.values[name] === value) return;
  patchRemote(key, (d) => ({ values: { ...d.values, [name]: value } }));
  if (s.phase !== "running") return; // start values go out with the DEFINE
  const r = rt(key);
  r.pending.add(name);
  if (!merge) flush(key);
  else if (r.frame === null) r.frame = requestAnimationFrame(() => { r.frame = null; flush(key); });
}

function stopTimers(key: string): void {
  const r = rt(key);
  if (r.frame !== null) cancelAnimationFrame(r.frame);
  r.frame = null;
  r.pending.clear();
  if (r.refresh !== null) clearInterval(r.refresh);
  r.refresh = null;
}

/** File a device runs of the active project in this run (its bound file when unknown). */
function deviceEntry(key: string, target?: RunTarget): string {
  const t = target ?? lastRunOf(key);
  if (t?.kind === "entry" && t.projectId === useApp.getState().mfp.id) return t.entry;
  return entryFor(key);
}

/** Layout files of the active project that apply to a device. */
function layoutsFor(key: string, target?: RunTarget): { name: string; layout: NonNullable<ReturnType<typeof tryParseLayout>> }[] {
  const entry = deviceEntry(key, target);
  const out = [];
  for (const f of useApp.getState().mfp.files) {
    if (!isRemoteFile(f.name)) continue;
    const layout = tryParseLayout(f.content);
    if (layout && layoutAppliesTo(layout, entry)) out.push({ name: f.name, layout });
  }
  return out;
}

/** The controls a device gets and their start values. Throws with a user-facing message on duplicate names / ids. */
function deviceControls(key: string, target?: RunTarget): { syms: RemoteSymbol[]; values: Record<string, RemoteValue>; layouts: string[] } {
  const syms: RemoteSymbol[] = [];
  const values: Record<string, RemoteValue> = {};
  const layouts = layoutsFor(key, target);
  for (const { name, layout } of layouts) {
    for (const w of layout.widgets) {
      for (const s of widgetSymbols(w, name)) {
        syms.push(s);
        if (s.role === "control") values[s.name] = initialValue(s, w);
      }
    }
  }
  const conflicts = symbolConflicts(syms);
  if (conflicts.names.size || conflicts.ids.size) {
    throw new Error(t("remote.session.conflict"));
  }
  return { syms: syms.filter((s) => s.role === "control"), values, layouts: layouts.map((l) => l.name) };
}

/**
 * DEFINE a device's controls and SET their start values (phase "starting").
 * Resolves to false when there is nothing to set up or this start was overtaken.
 */
async function define(key: string, target?: RunTarget): Promise<boolean> {
  const st = useApp.getState();
  const device = st.devices[key];
  if (!device || layoutsFor(key, target).length === 0) { toIdle(key); return false; }
  const remote = device.handle.remote;
  if (!remote) {
    toIdle(key);
    st.appendConsole("info", `[${t("remote.session.log", { reason: t("remote.session.needsFirmware") })}]\n`, key);
    return false;
  }
  let syms: RemoteSymbol[], values: Record<string, RemoteValue>, layouts: string[];
  try {
    ({ syms, values, layouts } = deviceControls(key, target));
  } catch (e) {
    toIdle(key);
    throw e;
  }
  // Reload: controls that still exist with the same kind of value keep it.
  if (isReloading(key)) {
    const prev = remoteOf(useRemoteSession.getState(), key).values;
    for (const name of Object.keys(values)) {
      if (name in prev && typeof prev[name] === typeof values[name]) values[name] = prev[name];
    }
  }
  const r = rt(key);
  const gen = ++r.generation;
  stopTimers(key);
  r.controls = new Map(syms.map((s) => [s.name, s]));
  patchRemote(key, () => ({ phase: "starting", values, layouts }));
  try {
    await remote.clear();
    if (syms.length) {
      await remote.define(syms.map((s) => ({ id: s.id, type: s.type, name: s.name })));
      await remote.set(entriesFor(key, r.controls.keys()), { ack: true });
    }
  } catch (e) {
    if (gen === r.generation) {
      ++r.generation;
      patchRemote(key, () => ({ phase: "idle" }));
    }
    throw e;
  }
  return gen === r.generation;
}

/** The program is running: send everything changed while starting, then refresh periodically. */
function stream(key: string): void {
  if (remoteOf(useRemoteSession.getState(), key).phase !== "starting") return;
  patchRemote(key, () => ({ phase: "running" }));
  const r = rt(key);
  send(key, r.controls.keys());
  r.refresh = setInterval(() => send(key, r.controls.keys()), REFRESH_MS);
}

/** Drop a session that never got going (nothing to set up, or a reload whose restart failed). */
function toIdle(key: string): void {
  if (remoteOf(useRemoteSession.getState(), key).phase === "idle") return;
  ++rt(key).generation;
  stopTimers(key);
  patchRemote(key, () => ({ phase: "idle" }));
}

/**
 * The program ended or the hub went away: back to edit mode. During a reload
 * the session waits in "starting" for the restart instead (values kept,
 * control changes go out with the next DEFINE).
 */
function ended(key: string, reason: "disconnected" | "programEnded"): void {
  ++rt(key).generation;
  if (remoteOf(useRemoteSession.getState(), key).phase === "idle") return;
  stopTimers(key);
  const remote = remoteFacet(key);
  if (remote) remote.clear().catch(() => { /* hub gone or busy: values reset on disconnect anyway */ });
  if (remote && isReloading(key)) {
    patchRemote(key, () => ({ phase: "starting" }));
    return;
  }
  patchRemote(key, () => ({ phase: "idle" }));
  useApp.getState().appendConsole("info", `[${t("remote.session.log", { reason: t(`remote.session.${reason}`) })}]\n`, key);
}

/** The device disconnected: end its session and drop its state. */
export function remoteDeviceGone(key: string): void {
  ended(key, "disconnected");
  stopTimers(key);
  runtimes.delete(key);
  useRemoteSession.setState((s) => {
    if (!s.devices[key]) return s;
    const devices = { ...s.devices };
    delete devices[key];
    return { devices };
  });
}

/** A program was seen running that the editor didn't set up (hub menu, running on connect). */
async function attachLate(key: string): Promise<void> {
  try {
    if (await define(key) && useApp.getState().devices[key]?.running) stream(key);
  } catch (e) {
    useApp.getState().appendConsole("err", `[${t("remote.session.log", { reason: (e as Error).message })}]\n`, key);
  }
}

let started = false;

/** Follow every device's program state. Idempotent. */
export function startRemoteSession(): void {
  if (started) return;
  started = true;
  // Before the editor runs a program: set up that device's controls (errors abort its run).
  setBeforeRunHook(async (key, target) => {
    const r = rt(key);
    r.prepared = false;
    await define(key, target);
    r.prepared = true;
  });
  // Live mode: the program runs in the editor and uses these controls directly.
  setLiveRemoteBridge({
    controls: (key) => {
      const s = remoteOf(useRemoteSession.getState(), key);
      if (s.phase === "idle") return null;
      return [...rt(key).controls.values()].map((c) => ({ id: c.id, name: c.name, type: c.type, value: s.values[c.name] ?? remoteDefault(c.type) }));
    },
    subscribe: (cb) => useRemoteSession.subscribe(cb),
    apply: applyRemoteEvent,
  });
  // A reload that didn't start the program again: now it's really over.
  setReloadEndHook((key) => {
    if (remoteOf(useRemoteSession.getState(), key).phase !== "idle" && !useApp.getState().devices[key]?.running) ended(key, "programEnded");
  });
  const unsub = useApp.subscribe((s, prev) => {
    if (s.devices === prev.devices) return;
    for (const key of Object.keys(s.devices)) {
      const now = s.devices[key].running;
      const before = prev.devices[key]?.running ?? false;
      if (now === before) continue;
      const r = rt(key);
      if (!now) { r.prepared = false; ended(key, "programEnded"); continue; }
      const wasPrepared = r.prepared;
      r.prepared = false;
      const phase = remoteOf(useRemoteSession.getState(), key).phase;
      if (phase === "starting") stream(key);
      else if (phase === "idle" && !wasPrepared) void attachLate(key);
    }
  });
  // Dev hot reload replaces this module: the old copy must stop following the
  // hubs, or it keeps streaming its own (start) values next to the new one's.
  import.meta.hot?.dispose(() => {
    unsub();
    for (const [key, r] of runtimes) { stopTimers(key); ++r.generation; }
    setBeforeRunHook(null);
    setReloadEndHook(null);
    setLiveRemoteBridge(null);
  });
  // Programs already running (hot reload mid-run): take them over.
  const st = useApp.getState();
  for (const key of st.deviceOrder) if (st.devices[key]?.running) void attachLate(key);
}
