// @vitest-environment node
// Live mode: real Pyodide (node_modules/pyodide, JSPI) running programs
// against the B2OP driver on a simulated hub.
import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { loadPyodide } from "pyodide";
import { connectDevice, type DeviceHandle } from "../src/device/drivers";
import type { MockTransport } from "../src/device/sim/mockHub";
import { LivePyRuntime, hasJspi, type LiveProgram } from "../src/run/live/pyRuntime";
import { emptyMirror, applyMirrorPatch } from "../src/run/live/mirror";

let h: DeviceHandle;
let hubT: MockTransport;

beforeAll(async () => {
  h = await connectDevice({ kind: "mock", mock: {} });
  hubT = h.transport as MockTransport;
});
afterAll(async () => { await h.disconnect(); });

async function run(src: string, opts: { files?: { path: string; text: string }[]; onOut?: (text: string, rt: LivePyRuntime) => void; mirror?: LiveProgram["mirror"] } = {}) {
  let out = "", err = "";
  // eslint-disable-next-line prefer-const
  let rt: LivePyRuntime;
  rt = await LivePyRuntime.create(loadPyodide as never, h.liveRun!, (s, t) => {
    if (s === "out") { out += t; opts.onOut?.(t, rt); } else err += t;
  });
  const res = await rt.run({
    files: [{ path: "main.py", text: src }, ...(opts.files ?? [])],
    entry: "main.py", fwVersion: "v9.9.9",
    ports: [["A", 0], ["B", 1], ["C", 2], ["D", 3], ["E", 4], ["F", 5]],
    mirror: opts.mirror ?? emptyMirror(),
  });
  return { res, out, err };
}

describe("live runtime (Pyodide)", () => {
  it("has JSPI in the test process", () => {
    expect(hasJspi()).toBe(true);
  });

  it("runs a program: port CMDs, typed devices on the hub, mirror reads, time", async () => {
    hubT.cmdLog = []; hubT.execLog = []; hubT.evalLog = [];
    const m = emptyMirror();
    applyMirrorPatch(m, { buttons: 0b1000, orientation: [10, 20, 30], battery: [7400, 55, 1], portTypes: [[1, 48]], portValues: [[1, 2, [123]]] });
    const { res, out, err } = await run(`
import hub, time
from lpf2 import devices
hub.ports.A.startPower(50)
print("left", hub.buttons.left(), "center", hub.buttons.center())
m = hub.ports.B.device(devices.encoder_motor)
m.startSpeed(30)
print(hub.imu.pitch, hub.battery.percent(), hub.ports.B.getDeviceType(), hub.ports.B.getValue(2, 0))
t0 = time.ticks_ms()
time.sleep_ms(20)
print("slept", time.ticks_diff(time.ticks_ms(), t0) >= 15)
print(hub.fw_version)
`, { mirror: m });
    expect(err).toBe("");
    expect(res).toEqual({ ok: true });
    expect(out).toContain("left True center False");
    expect(out).toContain("10.0 55 48 123.0");
    expect(out).toContain("slept True");
    expect(out).toContain("v9.9.9");
    expect(hubT.cmdLog.map((c) => [...c])).toEqual([[0x01, 0, 50], [0x02, 1, 30, 100]]);
    expect(hubT.execLog).toContain("_lo[1] = hub.ports.B.device(lpf2.devices.encoder_motor)");
  });

  it("reports exceptions with the program's own frames", async () => {
    const { res, err } = await run(`
def f():
    return 1 / 0
f()
`);
    expect(res.ok).toBe(false);
    expect(res.error).toBe("ZeroDivisionError: division by zero");
    expect(err).toContain('File "main.py", line 3, in f');
    expect(err).not.toContain("_live");
  });

  it("imports sibling modules; hub.exit() ends normally", async () => {
    const { res, out } = await run(`
import helper, hub
print(helper.twice(21))
hub.exit()
print("not reached")
`, { files: [{ path: "helper.py", text: "def twice(x):\n    return 2 * x\n" }] });
    expect(res).toEqual({ ok: true });
    expect(out).toBe("42\n");
  });

  it("hub-side values come back through EVAL; hub errors raise", async () => {
    hubT.evalHandler = (e) => {
      if (e === "hub.ports.A.getModeCount()") return "4";
      if (e.includes("getValueStr")) throw new Error("Traceback (most recent call last):\nValueError: bad mode");
      return "None";
    };
    const { res, out } = await run(`
import hub
print(hub.ports.A.getModeCount())
try:
    hub.ports.A.getValueStr(9)
except Exception as e:
    print(type(e).__name__, e)
`);
    hubT.evalHandler = () => "None";
    expect(res).toEqual({ ok: true });
    expect(out).toBe("4\nHubError ValueError: bad mode\n");
  });

  it("button callbacks run as tasks alongside the program", async () => {
    const { res, out } = await run(`
import hub, time
hits = []
@hub.buttons.on("left")
def pressed():
    time.sleep_ms(5)
    hits.append(1)
print("ready")
for _ in range(100):
    if hits:
        break
    time.sleep_ms(5)
print("hits", len(hits))
`, { onOut: (t, rt) => { if (t.includes("ready")) setTimeout(() => rt.patch({ presses: ["left", "right"] }), 10); } });
    expect(res).toEqual({ ok: true });
    expect(out).toBe("ready\nhits 1\n");
  });
});
