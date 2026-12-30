// Runs one live-mode program in Pyodide: the project files and the hub shims
// (src/run/live/py) in its file system, hub calls through `host`, the hub's
// state from mirror patches. Independent of where it runs (Web Worker in the
// app, the test process in tests).
//
// Needs JSPI (WebAssembly.Suspending): shim calls block the Python stack with
// pyodide.ffi.run_sync while the editor talks to the hub.

import type { PyodideInterface } from "pyodide";
import { applyMirrorPatch, emptyMirror, type Mirror, type MirrorPatch } from "./mirror";
import type { RemoteEvent } from "../../device/protocol";

/** The desktop app's own files among the shims (its host for CPython and its start). */
const DESKTOP_ONLY = new Set(["_host_pipe.py", "_live_main.py"]);

/** Python sources of the shims, by path relative to py/ (e.g. "hub/__init__.py"). */
const SHIMS: Record<string, string> = Object.fromEntries(
  Object.entries(import.meta.glob("./py/**/*.py", { query: "?raw", import: "default", eager: true }) as Record<string, string>)
    .map(([k, v]) => [k.replace(/^\.\/py\//, ""), v] as [string, string])
    .filter(([k]) => !DESKTOP_ONLY.has(k)),
);

/** Hub calls a program makes (answered by the editor). */
export interface LiveHostApi {
  /** Binary CMD [CmdId][args…] → reply payload. */
  cmd(payload: Uint8Array): Promise<Uint8Array>;
  exec(code: string): Promise<void>;
  /** → repr of the value. */
  eval(expr: string): Promise<string>;
  /** `remote` program messages / control changes, for the editor's controller. */
  remote(ev: RemoteEvent): Promise<void>;
}

/**
 * Run on the hub when the program starts: what the shims' hub-side code uses.
 * `_lo` keeps hub objects the program uses; `_lv` returns a call's value when
 * it is a literal, else keeps the object and returns ("__obj__", key, type).
 */
export const HUB_SESSION_SETUP =
  "import hub, lpf2, time, machine; _lo = {}; "
  + "_lv = lambda v: v if v is None or isinstance(v, (bool, int, float, str, bytes, tuple, list, dict)) "
  + "else (bytes(v) if isinstance(v, bytearray) else (_lo.update({id(v): v}) or ('__obj__', id(v), type(v).__name__)))";

export interface LiveProgram {
  /** Project files (text), paths relative to the project root as on the hub. */
  files: { path: string; text: string }[];
  /** Path of the file to run (relative). */
  entry: string;
  /** Hub firmware version (hub.fw_version). */
  fwVersion: string;
  /** Ports the board has: [name, index]. */
  ports: [string, number][];
  /** Hub state when the program starts. */
  mirror: Mirror;
}

export interface LiveResult {
  ok: boolean;
  /** The exception line when !ok. */
  error?: string;
}

export type OutputSink = (stream: "out" | "err", text: string) => void;

const LIB = "/live_lib";
const ROOT = "/project";

/** True when this JS engine can suspend WebAssembly for promises (JSPI). */
export function hasJspi(): boolean {
  return typeof (WebAssembly as unknown as { Suspending?: unknown }).Suspending === "function";
}

/** Zero-delay macrotask (lets queued messages / timers run). */
function tick(): Promise<void> {
  if (typeof MessageChannel === "function") {
    return new Promise((resolve) => {
      const ch = new MessageChannel();
      ch.port1.onmessage = () => { ch.port1.close(); resolve(); };
      ch.port2.postMessage(0);
    });
  }
  return new Promise((resolve) => setTimeout(resolve, 0));
}

function mkdirs(py: PyodideInterface, path: string): void {
  let cur = "";
  for (const seg of path.split("/").filter(Boolean)) {
    cur += "/" + seg;
    try { py.FS.mkdir(cur); } catch { /* exists */ }
  }
}

function writeFile(py: PyodideInterface, path: string, text: string): void {
  mkdirs(py, path.slice(0, path.lastIndexOf("/")));
  py.FS.writeFile(path, text);
}

export class LivePyRuntime {
  private mirror: Mirror = emptyMirror();
  private onPresses: ((names: string[]) => void) | null = null;
  private onNet: ((name: string, value: unknown, sender: string) => void) | null = null;
  private stopFn: (() => void) | null = null;
  private outDecoders = { out: new TextDecoder(), err: new TextDecoder() };

  private readonly py: PyodideInterface;
  private readonly host: LiveHostApi;
  private readonly out: OutputSink;

  private constructor(py: PyodideInterface, host: LiveHostApi, out: OutputSink) {
    this.py = py;
    this.host = host;
    this.out = out;
  }

  /** Load Pyodide (`load` = its loadPyodide) and prepare a runtime. */
  static async create(
    load: (opts?: Record<string, unknown>) => Promise<PyodideInterface>,
    host: LiveHostApi,
    out: OutputSink,
    loadOptions: Record<string, unknown> = {},
  ): Promise<LivePyRuntime> {
    const py = await load({ ...loadOptions, fullStdLib: false });
    return new LivePyRuntime(py, host, out);
  }

  /** New hub state (also delivers button presses and hub.net messages to the program). */
  patch(p: MirrorPatch): void {
    applyMirrorPatch(this.mirror, p);
    if (p.presses?.length && this.onPresses) this.onPresses(p.presses);
    if (p.net?.length && this.onNet) for (const m of p.net) this.onNet(m.name, m.value, m.sender);
  }

  /** Ask the program to stop (at its next hub call / sleep). */
  stop(): void {
    this.stopFn?.();
  }

  /** Run the program to its end. */
  async run(prog: LiveProgram): Promise<LiveResult> {
    const { py, host } = this;
    this.mirror = prog.mirror;
    const raw = (stream: "out" | "err") => ({
      write: (buf: Uint8Array) => {
        const text = this.outDecoders[stream].decode(buf, { stream: true });
        if (text) this.out(stream, text);
        return buf.length;
      },
    });
    py.setStdout(raw("out"));
    py.setStderr(raw("err"));

    const start = performance.now();
    const mirror = () => this.mirror;
    py.registerJsModule("_b2op", {
      cmd: (p: Uint8Array) => host.cmd(p),
      exec_: (code: string) => host.exec(code),
      eval_: (expr: string) => host.eval(expr),
      remote: (ev: RemoteEvent) => host.remote(ev),
      wallNow: () => Date.now(),
      sleep: (ms: number) => new Promise((r) => setTimeout(r, ms)),
      tick,
      now: () => performance.now() - start,
      fwVersion: prog.fwVersion,
      portList: () => prog.ports.filter(([, i]) => i < 6),
      // Read on every access: patched in place as the hub reports changes.
      get mirror() { return mirror(); },
      portValues: (i: number, mode: number) => this.mirror.ports[i]?.values[mode] ?? null,
    });

    for (const [rel, src] of Object.entries(SHIMS)) writeFile(py, `${LIB}/${rel}`, src);
    for (const f of prog.files) writeFile(py, `${ROOT}/${f.path}`, f.text);
    const entry = `${ROOT}/${prog.entry}`;
    const entryDir = entry.slice(0, entry.lastIndexOf("/"));

    py.runPython(`
import os, sys
sys.path[:0] = [${JSON.stringify(entryDir)}, ${JSON.stringify(LIB)}]
os.chdir(${JSON.stringify(ROOT)})
import _host_pyodide
sys.modules["_live_host"] = _host_pyodide
import _live, _time_patch
`);
    const live = py.pyimport("_live");
    this.onPresses = (names) => {
      const fn = live._on_presses;
      try { fn(py.toPy(names)); } finally { fn.destroy?.(); }
    };
    this.onNet = (name, value, sender) => {
      const fn = live._on_net;
      try { fn(name, value, sender); } finally { fn.destroy?.(); }
    };
    this.stopFn = () => live.request_exit();

    try {
      // Objects the program's devices use live on the hub, in the session's globals.
      await host.exec(HUB_SESSION_SETUP);
      const err = (await py.runPythonAsync(`import _live\n_live.run_main(${JSON.stringify(entry)})`)) as string;
      return err ? { ok: false, error: err } : { ok: true };
    } catch (e) {
      const msg = (e as Error).message ?? String(e);
      this.out("err", msg.endsWith("\n") ? msg : msg + "\n");
      return { ok: false, error: msg.split("\n").filter(Boolean).pop() ?? msg };
    } finally {
      this.flush();
      this.onPresses = null;
      this.onNet = null;
      this.stopFn = null;
      live.destroy?.();
    }
  }

  private flush(): void {
    for (const s of ["out", "err"] as const) {
      const rest = this.outDecoders[s].decode();
      if (rest) this.out(s, rest);
    }
  }
}
