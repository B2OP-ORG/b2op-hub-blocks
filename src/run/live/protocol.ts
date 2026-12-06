// Messages between the editor and the live-mode Web Worker.

import type { MirrorPatch } from "./mirror";
import type { LiveProgram, LiveResult } from "./pyRuntime";

/** Pyodide release the worker loads (same version as the `pyodide` dev dependency). */
export const PYODIDE_VERSION = "314.0.8";
export const PYODIDE_URL = `https://cdn.jsdelivr.net/pyodide/v${PYODIDE_VERSION}/full/`;

export type HostOp = "cmd" | "exec" | "eval" | "remote";

export type ToWorker =
  /** Load Python now (a spare worker waiting for the next Run). */
  | { t: "load"; pyodideUrl: string }
  /** Run the program (loads Python first if `load` didn't). */
  | { t: "start"; program: LiveProgram; pyodideUrl: string }
  | { t: "patch"; patch: MirrorPatch }
  | { t: "reply"; id: number; ok: true; value: unknown }
  | { t: "reply"; id: number; ok: false; error: string }
  | { t: "stop" };

export type FromWorker =
  | { t: "ready" }
  | { t: "call"; id: number; op: HostOp; arg: unknown }
  | { t: "out"; stream: "out" | "err"; text: string }
  | { t: "done"; result: LiveResult }
  | { t: "fail"; error: string };
