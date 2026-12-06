// Web Worker running one live-mode program in Pyodide. Hub calls go to the
// editor as `call` messages; the editor terminates the worker to stop it hard.
//
// `load` starts loading Python ahead of time (spare workers, see workerPool);
// `start` runs the program, loading first when that hasn't happened yet.

import type { PyodideInterface } from "pyodide";
import { LivePyRuntime } from "./pyRuntime";
import type { FromWorker, HostOp, ToWorker } from "./protocol";
import type { MirrorPatch } from "./mirror";
import { applyMirrorPatch } from "./mirror";

const post = (m: FromWorker) => (self as unknown as Worker).postMessage(m);

let rt: LivePyRuntime | null = null;
let loading: Promise<LivePyRuntime | null> | null = null;
let started = false;
let early: MirrorPatch[] = [];
let nextId = 1;
const pending = new Map<number, { resolve: (v: unknown) => void; reject: (e: Error) => void }>();

function call<T>(op: HostOp, arg: unknown): Promise<T> {
  const id = nextId++;
  return new Promise<T>((resolve, reject) => {
    pending.set(id, { resolve: resolve as (v: unknown) => void, reject });
    post({ t: "call", id, op, arg });
  });
}

/** Load Pyodide once; posts `ready` (or `fail`). */
function load(pyodideUrl: string): Promise<LivePyRuntime | null> {
  loading ??= (async () => {
    try {
      const mod = (await import(/* @vite-ignore */ `${pyodideUrl}pyodide.mjs`)) as {
        loadPyodide: (opts?: Record<string, unknown>) => Promise<PyodideInterface>;
      };
      const r = await LivePyRuntime.create(mod.loadPyodide, {
        cmd: (p) => call<Uint8Array>("cmd", p),
        exec: (code) => call<void>("exec", code),
        eval: (expr) => call<string>("eval", expr),
        remote: (ev) => call<void>("remote", ev),
      }, (stream, text) => post({ t: "out", stream, text }), { indexURL: pyodideUrl });
      post({ t: "ready" });
      return r;
    } catch (e) {
      post({ t: "fail", error: (e as Error).message ?? String(e) });
      return null;
    }
  })();
  return loading;
}

async function start(m: Extract<ToWorker, { t: "start" }>): Promise<void> {
  if (started) return; // one program per worker
  started = true;
  const r = await load(m.pyodideUrl);
  if (!r) return;
  // State that arrived while Pyodide loaded.
  for (const p of early) applyMirrorPatch(m.program.mirror, p);
  early = [];
  rt = r;
  const result = await r.run(m.program);
  post({ t: "done", result });
}

self.onmessage = (e: MessageEvent<ToWorker>) => {
  const m = e.data;
  switch (m.t) {
    case "load":
      void load(m.pyodideUrl);
      break;
    case "start":
      void start(m);
      break;
    case "patch":
      if (rt) rt.patch(m.patch);
      else early.push(m.patch);
      break;
    case "reply": {
      const w = pending.get(m.id);
      if (!w) break;
      pending.delete(m.id);
      if (m.ok) w.resolve(m.value);
      else w.reject(new Error(m.error));
      break;
    }
    case "stop":
      rt?.stop();
      break;
  }
};
