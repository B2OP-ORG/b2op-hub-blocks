// Spare live-mode workers (Python preloaded): when they load, how Run takes
// one, and that they go away with live mode. A fake Worker stands in.
import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { act } from "@testing-library/react";
import { useApp } from "../src/state/store";
import { newMultiFileProject } from "../src/project/format";
import { connect, disconnectAll } from "../src/run/connections";
import { runProject } from "../src/run/deviceSync";
import type { MockTransport } from "../src/device/sim/mockHub";
import { clearSpares, setLiveWorkerFactory, spareCount, startLiveWarmup, type WorkerLike } from "../src/run/live/workerPool";
import type { FromWorker, ToWorker } from "../src/run/live/protocol";

class FakeWorker implements WorkerLike {
  static all: FakeWorker[] = [];
  sent: ToWorker[] = [];
  terminated = false;
  onmessage: ((e: MessageEvent<FromWorker>) => void) | null = null;
  onerror: ((e: ErrorEvent) => void) | null = null;
  constructor() { FakeWorker.all.push(this); }
  postMessage(m: ToWorker) {
    this.sent.push(m);
    // A program "runs" and ends right away.
    if (m.t === "start") queueMicrotask(() => this.emit({ t: "done", result: { ok: true } }));
  }
  emit(m: FromWorker) { this.onmessage?.({ data: m } as MessageEvent<FromWorker>); }
  terminate() { this.terminated = true; }
}
setLiveWorkerFactory(() => new FakeWorker());

let stopWarmup: () => void;

function setLiveMode(on: boolean) {
  act(() => useApp.getState().updateSettings({ liveMode: on }));
}

beforeEach(async () => {
  await disconnectAll();
  clearSpares();
  FakeWorker.all = [];
  const p = newMultiFileProject("Pool Test", "python");
  p.files[0].content = "print(1)\n";
  useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id });
  stopWarmup = startLiveWarmup();
});
afterEach(async () => {
  stopWarmup();
  clearSpares();
  await disconnectAll();
});

const alive = () => FakeWorker.all.filter((w) => !w.terminated);

describe("live worker pool", () => {
  it("loads a spare per live-capable hub while live mode is on, frees them when it's off", async () => {
    setLiveMode(true);
    expect(spareCount()).toBe(0); // no hub yet
    await act(async () => { await connect({ kind: "mock", mock: { chipId: "00000000000A" } }); });
    expect(spareCount()).toBe(1);
    expect(alive()[0].sent).toEqual([{ t: "load", pyodideUrl: expect.stringContaining("pyodide") }]);
    // Hubs without live support (old firmware) don't count.
    await act(async () => { await connect({ kind: "mock", mock: { chipId: "00000000000B", protoVer: 0x01060000 } }); });
    expect(spareCount()).toBe(1);
    await act(async () => { await connect({ kind: "mock", mock: { chipId: "00000000000C" } }); });
    expect(spareCount()).toBe(2);
    setLiveMode(false);
    expect(spareCount()).toBe(0);
    expect(alive()).toEqual([]);
  });

  it("Run takes a loaded spare (no loading wait) and a new one starts loading", async () => {
    setLiveMode(true);
    let key: string | null = null;
    await act(async () => { key = await connect({ kind: "mock", mock: {} }); });
    const spare = alive()[0];
    spare.emit({ t: "ready" });
    const t = useApp.getState().devices[key!].handle.transport as MockTransport;
    expect(await runProject()).toBe(true);
    await vi.waitFor(() => expect(t.liveSessionEnd).toEqual({ ok: true, message: "" }));
    // The program ran in the spare, which then was terminated (one run per worker).
    expect(spare.sent.map((m) => m.t)).toEqual(["load", "start"]);
    expect(spare.terminated).toBe(true);
    // A fresh spare is loading for the next Run.
    expect(spareCount()).toBe(1);
    expect(alive()).toHaveLength(1);
    expect(alive()[0]).not.toBe(spare);
    expect(useApp.getState().console.map((c) => c.text).join("")).not.toContain("loading Python");
  });

  it("a spare that fails to load is dropped and not retried at once", async () => {
    setLiveMode(true);
    await act(async () => { await connect({ kind: "mock", mock: {} }); });
    const spare = alive()[0];
    spare.emit({ t: "fail", error: "offline" });
    expect(spare.terminated).toBe(true);
    expect(spareCount()).toBe(0);
    setLiveMode(false);
    setLiveMode(true);
    expect(spareCount()).toBe(0);
  });
});
