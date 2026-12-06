// Spare live-mode workers with Python already loaded, so Run starts at once.
//
// Each run still gets its own fresh worker (clean interpreter; Stop terminates
// it), but loading Pyodide (~1–2 s) happens ahead of time: while live mode is
// on, one spare per connected hub that can run live programs (at most
// MAX_SPARES) loads in the background, and a taken spare is replaced right
// away. Live mode off / no such hub: the spares are terminated (memory).

import { useApp } from "../../state/store";
import { hasJspi } from "./pyRuntime";
import { PYODIDE_URL, type FromWorker, type ToWorker } from "./protocol";

/** What the pool needs of a Worker (tests use a fake). */
export interface WorkerLike {
  postMessage(m: ToWorker): void;
  onmessage: ((e: MessageEvent<FromWorker>) => void) | null;
  onerror: ((e: ErrorEvent) => void) | null;
  terminate(): void;
}

/** A worker loading / having loaded Python. */
export interface WarmWorker {
  worker: WorkerLike;
  /** Python loaded (the worker's `ready` already arrived). */
  ready: boolean;
}

const MAX_SPARES = 4;
/** After a spare failed to load (offline?), wait this long before loading spares again. */
const RETRY_AFTER_FAIL_MS = 30_000;

let makeWorker: () => WorkerLike = () =>
  new Worker(new URL("./liveWorker.ts", import.meta.url), { type: "module" }) as unknown as WorkerLike;

/** Tests: create something else than a real Worker. */
export function setLiveWorkerFactory(f: () => WorkerLike): void {
  makeWorker = f;
}

/** A new worker (cold: Python loads when its program starts). */
export function newLiveWorker(): WorkerLike {
  return makeWorker();
}

const spares: WarmWorker[] = [];
let failedAt = -Infinity;

function spawnSpare(): WarmWorker {
  const worker = makeWorker();
  const warm: WarmWorker = { worker, ready: false };
  const drop = () => {
    failedAt = Date.now();
    const i = spares.indexOf(warm);
    if (i >= 0) spares.splice(i, 1);
    worker.terminate();
  };
  worker.onmessage = (e) => {
    if (e.data.t === "ready") warm.ready = true;
    else if (e.data.t === "fail") drop();
  };
  worker.onerror = () => drop();
  worker.postMessage({ t: "load", pyodideUrl: PYODIDE_URL });
  return warm;
}

/** How many spares to keep now. */
function wanted(): number {
  const s = useApp.getState();
  if (!s.mfp.settings.liveMode || !hasJspi()) return 0;
  if (Date.now() - failedAt < RETRY_AFTER_FAIL_MS) return 0;
  const hubs = s.deviceOrder.filter((k) => s.devices[k]?.handle.liveRun).length;
  return Math.min(hubs, MAX_SPARES);
}

/** Load / free spares to match what is wanted. */
export function reconcileSpares(): void {
  const n = wanted();
  while (spares.length > n) spares.pop()!.worker.terminate();
  while (spares.length < n) spares.push(spawnSpare());
}

/**
 * Take a spare (loaded or still loading) for a run, or null when there is
 * none. Its message handlers are the caller's from now on. A new spare
 * starts loading in its place.
 */
export function takeSpare(): WarmWorker | null {
  // Prefer one that finished loading.
  const i = Math.max(0, spares.findIndex((w) => w.ready));
  const warm = spares.splice(i, 1)[0] ?? null;
  if (warm) {
    warm.worker.onmessage = null;
    warm.worker.onerror = null;
  }
  reconcileSpares();
  return warm;
}

/** Spares now (tests / diagnostics). */
export function spareCount(): number {
  return spares.length;
}

/** Terminate every spare (tests). */
export function clearSpares(): void {
  while (spares.length) spares.pop()!.worker.terminate();
  failedAt = -Infinity;
}

/** Keep spares in line with live mode and the connected hubs. Returns the stop function. */
export function startLiveWarmup(): () => void {
  reconcileSpares();
  let last = "";
  return useApp.subscribe((s) => {
    // Only what decides the count (the store changes for many other reasons).
    const key = `${s.mfp.settings.liveMode}|${s.deviceOrder.filter((k) => s.devices[k]?.handle.liveRun).length}`;
    if (key === last) return;
    last = key;
    reconcileSpares();
  });
}
