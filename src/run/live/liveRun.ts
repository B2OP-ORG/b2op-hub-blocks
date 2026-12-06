// Live mode: run a program in the editor (Pyodide, in a Web Worker) while the
// hub runs a live session — the hub behaves as if the program ran there
// (PROG_START / PROG_END, its stop button, motors stopped at the end) and
// does what the program asks.
//
// One run per device. The hub's state stream feeds the program's mirror; the
// program's hub calls go through the device's liveRun facet. The run ends when
// the program ends (then the session ends with its result), or when the hub
// ends the session (Stop, the hub's button, disconnect: the worker is killed).

import { deviceLabel, useApp } from "../../state/store";
import type { DeviceHandle } from "../../device/drivers";
import type { NetEvent, RemoteEvent, RemoteType, RemoteValue } from "../../device/protocol";
import { applyMirrorPatch, emptyMirror, mirrorPatchOf, type MirrorPatch } from "./mirror";
import { hasJspi, type LiveProgram, type LiveResult } from "./pyRuntime";
import { PYODIDE_URL, type FromWorker, type HostOp, type ToWorker } from "./protocol";
import { newLiveWorker, takeSpare, type WarmWorker, type WorkerLike } from "./workerPool";
import { t } from "../../i18n";

/** Answers the program's hub calls. */
export type HostCall = (op: HostOp, arg: unknown) => Promise<unknown>;

/** Where a live program runs (a Web Worker; tests use the test process). */
export interface LiveEngine {
  /** Load Python and run `program` to its end. `onReady`: Python loaded, the program starts. */
  run(program: LiveProgram, host: HostCall, out: (stream: "out" | "err", text: string) => void, onReady: () => void): Promise<LiveResult>;
  patch(p: MirrorPatch): void;
  /** End it now (the program is not asked; its result promise never settles). */
  kill(): void;
}

/** Runs the program in a Web Worker: a spare one with Python loaded when there is one (workerPool). */
export class WorkerEngine implements LiveEngine {
  private worker: WorkerLike | null = null;
  private readonly warm: WarmWorker | null;

  constructor(warm: WarmWorker | null) {
    this.warm = warm;
  }

  run(program: LiveProgram, host: HostCall, out: (s: "out" | "err", text: string) => void, onReady: () => void): Promise<LiveResult> {
    const w = this.warm?.worker ?? newLiveWorker();
    this.worker = w;
    if (this.warm?.ready) onReady();
    const send = (m: ToWorker) => w.postMessage(m);
    return new Promise<LiveResult>((resolve, reject) => {
      w.onerror = (e) => reject(new Error(e.message || "worker error"));
      w.onmessage = (e: MessageEvent<FromWorker>) => {
        const m = e.data;
        switch (m.t) {
          case "ready": onReady(); break;
          case "out": out(m.stream, m.text); break;
          case "done": resolve(m.result); break;
          case "fail": reject(new Error(m.error)); break;
          case "call":
            host(m.op, m.arg).then(
              (value) => send({ t: "reply", id: m.id, ok: true, value }),
              (err) => send({ t: "reply", id: m.id, ok: false, error: (err as Error).message ?? String(err) }),
            );
            break;
        }
      };
      send({ t: "start", program, pyodideUrl: PYODIDE_URL });
    });
  }

  patch(p: MirrorPatch): void {
    this.worker?.postMessage({ t: "patch", patch: p } satisfies ToWorker);
  }

  kill(): void {
    this.worker?.terminate();
    this.worker = null;
  }
}

let engineFactory: () => LiveEngine = () => {
  if (!hasJspi()) throw new LiveUnsupportedError(t("live.noJspiTitle"), t("live.noJspiBody"));
  return new WorkerEngine(takeSpare());
};

/** Tests: run programs somewhere else than a Web Worker. */
export function setLiveEngineFactory(f: () => LiveEngine): void {
  engineFactory = f;
}

/** Live mode can't run here (browser / firmware); title + body for a dialog. */
export class LiveUnsupportedError extends Error {
  readonly title: string;
  constructor(title: string, body: string) {
    super(body);
    this.title = title;
  }
}

interface ActiveRun {
  name: string;
  /** PROG_START for this session arrived (an older session's PROG_END is ignored until then). */
  started: boolean;
  kill: () => void;
  /** Deliver a hub.net message the hub received to the program. */
  net?: (ev: NetEvent) => void;
}

/** The editor's remote controller, as live programs see it (registered by remote/session.ts). */
export interface LiveRemoteBridge {
  /** The controls live for a device with their values; null when its controller is idle. */
  controls(deviceKey: string): { id: number; name: string; type: RemoteType; value: RemoteValue }[] | null;
  /** Called on every change of any controller. */
  subscribe(onChange: () => void): () => void;
  /** A program message / control change from the program. */
  apply(deviceKey: string, ev: RemoteEvent): void;
}

let remoteBridge: LiveRemoteBridge | null = null;

export function setLiveRemoteBridge(b: LiveRemoteBridge | null): void {
  remoteBridge = b;
}

/** hub.net messages from the device (connections.ts): received ones go to its live program. */
export function liveNetEvent(deviceKey: string, ev: NetEvent): void {
  if (ev.received) active.get(deviceKey)?.net?.(ev);
}
const active = new Map<string, ActiveRun>();

/** Program events from the device (connections.ts): PROG_START / PROG_END. */
export function liveProgramEvent(deviceKey: string, kind: "start" | "end", path = ""): void {
  const run = active.get(deviceKey);
  if (!run) return;
  if (kind === "start") {
    if (path === run.name) run.started = true;
  } else if (run.started) {
    run.kill(); // the hub ended the session (Stop, its button, hub.exit on the hub)
  }
}

/** Whether a live program runs for `deviceKey` (in the editor). */
export function isLiveRunning(deviceKey: string): boolean {
  return active.has(deviceKey);
}

export interface LiveRunRequest {
  deviceKey: string;
  /** Session name: the file's path on the hub. */
  name: string;
  /** Project text files, paths as on the hub (relative to the project folder). */
  files: { path: string; text: string }[];
  /** The file to run, as in `files`. */
  entry: string;
}

/** Wait for the first state from the hub (or give up after `ms`). */
function firstState(handle: DeviceHandle, ms: number, onPatch: (p: MirrorPatch) => void): { stop: () => void; ready: Promise<void> } {
  let resolve!: () => void;
  const ready = new Promise<void>((r) => { resolve = r; });
  const timer = setTimeout(resolve, ms);
  const ports = handle.profile?.ports ?? [];
  const stop = handle.live?.subscribe((lp) => { onPatch(mirrorPatchOf(lp, ports)); resolve(); }) ?? (() => {});
  if (!handle.live) resolve();
  return { stop, ready: ready.finally(() => clearTimeout(timer)) };
}

/**
 * Start a program live on a device. Resolves once the hub's session started,
 * with `done` settling when the run ends (program end, or the hub ended the
 * session). Throws (nothing started) when live mode isn't possible here
 * (LiveUnsupportedError) or the hub refused the session.
 */
export async function startLiveRun(req: LiveRunRequest): Promise<{ done: Promise<void> }> {
  const { deviceKey: key } = req;
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) throw new Error(t("runs.notConnected"));
  const lr = d.handle.liveRun;
  if (!lr) {
    throw new LiveUnsupportedError(t("live.noFirmwareTitle"), t("live.noFirmwareBody", { device: deviceLabel(st, key) }));
  }
  const engine = engineFactory();
  const log = (kind: "info" | "out" | "err", text: string) => useApp.getState().appendConsole(kind, text, key);

  log("info", `[${t("runs.log.runLive", { path: req.name })}]\n`);
  // Running from now on: a PROG_END (session ended by the hub) sets it back.
  useApp.getState().setRunning(key, true);
  let hubEnded!: () => void;
  const endedByHub = new Promise<"hub">((r) => { hubEnded = () => r("hub"); });
  const run: ActiveRun = { name: req.name, started: false, kill: () => hubEnded() };
  active.set(key, run);
  try {
    // Right after a Stop (Reload) the hub may still be ending the last program.
    for (let attempt = 0; ; attempt++) {
      try {
        await lr.begin(req.name);
        break;
      } catch (e) {
        if ((e as Error).message !== "busy" || attempt >= 10) throw e;
        await new Promise((r) => setTimeout(r, 100));
      }
    }
  } catch (e) {
    if (active.get(key) === run) active.delete(key);
    useApp.getState().setRunning(key, false);
    throw e;
  }

  return { done: runSession(req, d.handle, lr, engine, log, endedByHub, run) };
}

class HubEnded extends Error {}

const REMOTE_REFRESH_MS = 250;

async function runSession(
  req: LiveRunRequest, handle: DeviceHandle, lr: NonNullable<DeviceHandle["liveRun"]>, engine: LiveEngine,
  log: (kind: "info" | "out" | "err", text: string) => void, endedByHub: Promise<"hub">, run: ActiveRun,
): Promise<void> {
  const key = req.deviceKey;
  const mirror = emptyMirror();
  let engineStarted = false;
  const toProgram = (p: MirrorPatch) => {
    applyMirrorPatch(mirror, p);
    if (engineStarted) engine.patch(p);
  };
  const state = firstState(handle, 500, toProgram);

  // The remote controller's controls: on every change, and every REMOTE_REFRESH_MS
  // (keeps remote.age_ms() small while the controller is there, like the hub's).
  const pushRemote = () => {
    const c = remoteBridge?.controls(key);
    if (c) {
      const at = Date.now();
      toProgram({ remote: c.map((x) => ({ ...x, at })) });
    }
  };
  pushRemote();
  const unsubRemote = remoteBridge?.subscribe(pushRemote) ?? (() => {});
  const remoteTimer = setInterval(pushRemote, REMOTE_REFRESH_MS);
  run.net = (ev) => { if (engineStarted) engine.patch({ net: [{ name: ev.name, value: ev.value, sender: ev.peer }] }); };

  // Disconnected: the session is over (the hub ends it when the link drops).
  const unsubStore = useApp.subscribe((s) => {
    if (!s.devices[key]) run.kill();
  });

  const host: HostCall = (op, arg) => {
    switch (op) {
      case "cmd": return lr.cmd(arg as Uint8Array);
      case "exec": return lr.exec(arg as string);
      case "eval": return lr.eval(arg as string);
      case "remote":
        remoteBridge?.apply(key, arg as RemoteEvent);
        return Promise.resolve();
    }
  };

  let loading = true;
  const slow = setTimeout(() => { if (loading) log("info", `[${t("runs.log.loadingPython")}]\n`); }, 600);
  let outcome: LiveResult | "hub";
  try {
    if ((await Promise.race([state.ready, endedByHub])) === "hub") throw new HubEnded();
    const program: LiveProgram = {
      files: req.files, entry: req.entry, fwVersion: handle.identity.model.fw,
      ports: (handle.profile?.ports ?? []).map((p) => [p.name, p.idx]),
      mirror: structuredClone(mirror),
    };
    engineStarted = true;
    outcome = await Promise.race([
      engine.run(program, host, (s, text) => log(s, text), () => { loading = false; }),
      endedByHub,
    ]);
  } catch (e) {
    if (e instanceof HubEnded) {
      outcome = "hub";
    } else {
      const msg = (e as Error).message ?? String(e);
      log("err", `[${t("live.failed", { error: msg })}]\n`);
      outcome = { ok: false, error: msg };
    }
  } finally {
    loading = false;
    clearTimeout(slow);
    unsubStore();
    unsubRemote();
    clearInterval(remoteTimer);
    run.net = undefined;
    // Program messages belong to the program.
    remoteBridge?.apply(key, { op: "clear", ids: [] });
    state.stop();
    engine.kill();
    if (active.get(key) === run) active.delete(key);
  }
  if (outcome === "hub") return;
  // The program ended: so does the session (the hub sends PROG_END).
  try {
    await lr.end(outcome.ok, outcome.error ?? "");
  } catch {
    useApp.getState().setRunning(key, false);
  }
}

/** Stop a device's live program here (the session is ended by the caller / hub). */
export function killLiveRun(deviceKey: string): void {
  active.get(deviceKey)?.kill();
}
