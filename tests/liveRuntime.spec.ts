// @vitest-environment node
// Live mode: real Pyodide (node_modules/pyodide, JSPI) running programs
// against the B2OP driver on a simulated hub.
import { afterAll, beforeAll, describe, expect, it } from "vitest";
import { loadPyodide } from "pyodide";
import { connectDevice, type DeviceHandle } from "../src/device/drivers";
import type { MockTransport } from "../src/device/sim/mockHub";
import type { RemoteEvent } from "../src/device/protocol";
import { LivePyRuntime, hasJspi, type LiveProgram } from "../src/run/live/pyRuntime";
import { emptyMirror, applyMirrorPatch } from "../src/run/live/mirror";

let h: DeviceHandle;
let hubT: MockTransport;

beforeAll(async () => {
  h = await connectDevice({ kind: "mock", mock: {} });
  hubT = h.transport as MockTransport;
});
afterAll(async () => { await h.disconnect(); });

const remoteEvents: RemoteEvent[] = [];

async function run(src: string, opts: {
  files?: { path: string; text: string }[];
  onOut?: (text: string, rt: LivePyRuntime) => void;
  onRemote?: (ev: RemoteEvent, rt: LivePyRuntime) => void;
  mirror?: LiveProgram["mirror"];
} = {}) {
  let out = "", err = "";
  // eslint-disable-next-line prefer-const
  let rt: LivePyRuntime;
  rt = await LivePyRuntime.create(loadPyodide as never, { ...h.liveRun!, remote: async (ev) => { remoteEvents.push(ev); opts.onRemote?.(ev, rt); } }, (s, t) => {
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

  it("machine: pins use GPIO CMDs, other objects stay on the hub", async () => {
    hubT.cmdLog = []; hubT.execLog = []; hubT.evalLog = [];
    hubT.gpioLevels[4] = 1;
    hubT.evalHandler = (e) => {
      if (e.startsWith("_lv(machine.PWM(")) return "('__obj__', 1234, 'PWM')";
      if (e === "_lv(_lo[1234].duty())") return "512";
      if (e === "_lv(machine.unique_id())") return "b'\\x01\\x02'";
      return "None";
    };
    const { res, out, err } = await run(`
import machine
from machine import Pin, PWM
led = Pin(5, Pin.OUT)
led.on()
led.value(0)
btn = machine.Pin(4, machine.Pin.IN, machine.Pin.PULL_UP)
print("btn", btn.value())
pwm = PWM(led, freq=1000)
pwm.duty(512)
print("duty", pwm.duty())
print(machine.unique_id())
try:
    machine.Timer(0)
except NotImplementedError as e:
    print("timer:", e)
try:
    led.irq(lambda p: None)
except NotImplementedError:
    print("irq: no")
`);
    hubT.evalHandler = () => "None";
    expect(err).toBe("");
    expect(res).toEqual({ ok: true });
    expect(out).toBe("btn 1\nduty 512\nb'\\x01\\x02'\ntimer: machine.Timer is not available in live mode: use time.sleep_ms in a loop\nirq: no\n");
    expect(hubT.execLog).toContain("_lo[1] = machine.Pin(5, machine.Pin.OUT)");
    expect(hubT.execLog).toContain("_lo[2] = machine.Pin(4, machine.Pin.IN, machine.Pin.PULL_UP)");
    expect(hubT.cmdLog.map((c) => [...c])).toEqual([[0x24, 5, 1], [0x24, 5, 0], [0x25, 4]]);
    expect(hubT.evalLog).toContain("_lv(machine.PWM(_lo[1], freq=1000))");
    expect(hubT.evalLog).toContain("_lv(_lo[1234].duty(512))");
  });

  it("enumerations: the values come from the hub, once", async () => {
    hubT.evalLog = [];
    hubT.evalHandler = (e) => {
      if (e.endsWith("(lpf2.port_num.poweredup)")) return "{'A': 0, 'B': 1}";
      if (e.endsWith("(hub.peripherals)")) return "{'ESP32': 0, 'CH9434': 5}";
      return "None";
    };
    const { res, out, err } = await run(`
import hub
from lpf2 import port_num
print(port_num.poweredup.A, port_num.poweredup.B, hub.peripherals.CH9434)
try:
    port_num.nothing
except AttributeError as e:
    print(e)
`);
    hubT.evalHandler = () => "None";
    expect(err).toBe("");
    expect(res).toEqual({ ok: true });
    expect(out).toBe("0 1 5\nmodule 'lpf2.port_num' has no attribute 'nothing'\n");
    expect(hubT.evalLog.filter((e) => e.includes("port_num"))).toHaveLength(1);
  });

  it("neopixel: the buffer is kept here and written with one CMD (GRB order)", async () => {
    hubT.cmdLog = []; hubT.execLog = [];
    const { res, err } = await run(`
from machine import Pin
from neopixel import NeoPixel
np = NeoPixel(Pin(48), 2)
np[0] = (255, 0, 0)
np[1] = (0, 0, 10)
np.write()
print(np[0], len(np))
`);
    expect(err).toBe("");
    expect(res).toEqual({ ok: true });
    expect(hubT.execLog).toContain("machine.Pin(48, machine.Pin.OUT)");
    expect(hubT.cmdLog.map((c) => [...c])).toEqual([[0x26, 48, 0, 255, 0, 0, 0, 10]]);
  });

  it("remote: reads the controller's controls, sends program messages to the editor", async () => {
    remoteEvents.length = 0;
    const m = emptyMirror();
    m.remote = [{ id: 0, name: "speed", type: 0, value: 40, at: Date.now() }, { id: 1, name: "light", type: 2, value: true, at: Date.now() }];
    const { res, out, err } = await run(`
import remote
print(remote.speed, remote.get("light"), remote.get("nope", 7), remote.nope)
print(remote.age_ms("speed") < 30000, remote.age_ms("nope"))
remote.create_message(5, "dist", remote.FLOAT)
remote.send(5, 12)
remote.send(0, 0)
print(remote.items()["dist"], remote.speed)
try:
    remote.send(9, 1)
except ValueError:
    print("bad id")
try:
    remote.create_message(1, "other", int)
except ValueError:
    print("taken")
`, {
      mirror: m,
      // The editor applies a control change and pushes the new controls before answering.
      onRemote: (ev, rt) => {
        if (ev.op === "set" && ev.values[0].id === 0) rt.patch({ remote: [{ ...m.remote![0], value: ev.values[0].value }, m.remote![1]] });
      },
    });
    expect(err).toBe("");
    expect(res).toEqual({ ok: true });
    expect(out).toBe("40 True 7 0\nTrue None\n12.0 0\nbad id\ntaken\n");
    expect(remoteEvents).toEqual([
      { op: "define", defs: [{ id: 5, name: "dist", type: 1 }] },
      { op: "set", values: [{ id: 5, value: 12 }] },
      { op: "set", values: [{ id: 0, value: 0 }] },
    ]);
  });

  it("hub.net: sends through the hub, received messages reach last / received / on()", async () => {
    hubT.execLog = []; hubT.evalLog = [];
    hubT.evalHandler = (e) => (e === "hub.net.name()" ? "'Rex'" : "None");
    const { res, out, err } = await run(`
import hub, time
got = []
@hub.net.on("go")
def go(value, sender):
    got.append((value, sender))
print("name", hub.net.name())
hub.net.send("hello", 5, to="Bolt")
print("ready")
print("wait", hub.net.wait("go", 2000))
for _ in range(100):
    if got:
        break
    time.sleep_ms(5)
print(hub.net.last("go"), got, hub.net.received("go"))
`, { onOut: (t, rt) => { if (t.includes("ready")) setTimeout(() => rt.patch({ net: [{ name: "go", value: 50, sender: "Bolt" }] }), 10); } });
    hubT.evalHandler = () => "None";
    expect(err).toBe("");
    expect(res).toEqual({ ok: true });
    expect(out).toBe("name Rex\nready\nwait True\n50 [(50, 'Bolt')] False\n");
    expect(hubT.execLog).toContain("hub.net.send('hello', 5, to='Bolt')");
  });

  it("hub.audio blocks here while the hub plays; lcd calls run on the hub; lvgl is refused", async () => {
    hubT.execLog = []; hubT.evalLog = [];
    let polls = 0;
    hubT.evalHandler = (e) => (e === "hub.audio.is_finished()" ? (++polls >= 3 ? "True" : "False") : "None");
    const { res, out } = await run(`
import hub
hub.audio.beep(440, 100)
hub.lcd.fill(0xF800)
try:
    import lvgl
except ImportError as e:
    print("lvgl:", e)
`);
    hubT.evalHandler = () => "None";
    expect(res).toEqual({ ok: true });
    expect(polls).toBe(3);
    expect(hubT.evalLog).toContain("_lv(hub.audio.beep(440, 100, block=False))");
    expect(hubT.evalLog).toContain("_lv(hub.lcd.fill(63488))");
    expect(out).toContain("lvgl: lvgl is not available in live mode");
  });
});
