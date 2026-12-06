// @vitest-environment node
// Live mode end to end: Run (deviceSync) → live session on a simulated hub →
// the program in Pyodide (here in the test process instead of a Web Worker).
import { afterAll, beforeEach, describe, expect, it, vi } from "vitest";
import { loadPyodide } from "pyodide";
import { useApp } from "../src/state/store";
import { newMultiFileProject } from "../src/project/format";
import { runProject, setSyncAlertHandler, stopProject } from "../src/run/deviceSync";
import { connect, disconnectAll } from "../src/run/connections";
import type { MockTransport } from "../src/device/sim/mockHub";
import { LivePyRuntime } from "../src/run/live/pyRuntime";
import { isLiveRunning, setLiveEngineFactory, type LiveEngine } from "../src/run/live/liveRun";
import { PYODIDE_VERSION } from "../src/run/live/protocol";
import pyodidePkg from "pyodide/package.json";

class InProcessEngine implements LiveEngine {
  private rt: LivePyRuntime | null = null;
  async run(...[program, host, out, onReady]: Parameters<LiveEngine["run"]>) {
    this.rt = await LivePyRuntime.create(loadPyodide as never, {
      cmd: (p) => host("cmd", p) as Promise<Uint8Array>,
      exec: (c) => host("exec", c) as Promise<void>,
      eval: (e) => host("eval", e) as Promise<string>,
      remote: (ev) => host("remote", ev) as Promise<void>,
    }, out);
    onReady();
    return this.rt.run(program);
  }
  patch(p: Parameters<LiveEngine["patch"]>[0]) { this.rt?.patch(p); }
  kill() { this.rt?.stop(); }
}
setLiveEngineFactory(() => new InProcessEngine());

const alerts: string[] = [];
setSyncAlertHandler(async (title) => { alerts.push(title); });

async function hub(opts: ConstructorParameters<typeof MockTransport>[0] = {}) {
  const key = await connect({ kind: "mock", mock: opts });
  if (!key) throw new Error("connect failed");
  return { key, t: useApp.getState().devices[key].handle.transport as MockTransport };
}

function project(main: string) {
  const p = newMultiFileProject("Live Test", "python");
  p.files[0].content = main;
  p.settings.liveMode = true;
  useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, console: [] });
}

const consoleText = (kind?: string) => useApp.getState().console.filter((c) => !kind || c.kind === kind).map((c) => c.text).join("");

beforeEach(async () => {
  await disconnectAll();
  alerts.length = 0;
});
afterAll(async () => { await disconnectAll(); });

describe("live mode", () => {
  it("uses the same Pyodide as the dev dependency", () => {
    expect(pyodidePkg.version).toBe(PYODIDE_VERSION);
  });

  it("Run runs the program here: session begin / end, hub calls, output in the console", async () => {
    const { key, t } = await hub();
    project("import hub\nprint('hello live')\nhub.ports.A.startPower(40)\n");
    expect(await runProject()).toBe(true);
    await vi.waitFor(() => expect(t.liveSessionEnd).not.toBeNull(), { timeout: 20000 });
    expect(t.liveSessionEnd).toEqual({ ok: true, message: "" });
    expect(t.cmdLog.map((c) => [...c])).toContainEqual([0x01, 0, 40]);
    expect(Object.keys(t.files)).toEqual([]); // nothing uploaded
    await vi.waitFor(() => expect(useApp.getState().devices[key].running).toBe(false));
    expect(consoleText("out")).toContain("hello live");
    expect(consoleText()).toContain("run live");
    expect(isLiveRunning(key)).toBe(false);
  }, 30000);

  it("a failing program ends the session as an error with its traceback in the console", async () => {
    const { t } = await hub();
    project("x = 1\nprint(y)\n");
    expect(await runProject()).toBe(true);
    await vi.waitFor(() => expect(t.liveSessionEnd).not.toBeNull(), { timeout: 20000 });
    expect(t.liveSessionEnd).toEqual({ ok: false, message: "NameError: name 'y' is not defined" });
    expect(consoleText("err")).toContain('File "main.py", line 2, in <module>');
  }, 30000);

  it("Stop ends the hub's session and the program", async () => {
    const { key, t } = await hub();
    project("import time\nprint('loop')\nwhile True:\n    time.sleep_ms(10)\n");
    expect(await runProject()).toBe(true);
    await vi.waitFor(() => expect(consoleText("out")).toContain("loop"), { timeout: 20000 });
    await stopProject();
    await vi.waitFor(() => expect(isLiveRunning(key)).toBe(false));
    expect(useApp.getState().devices[key].running).toBe(false);
    expect(t.liveSession).toBeNull();
    expect(t.liveSessionEnd).toEqual({ ok: true, message: "" }); // ended by STOP, not by a SESSION_END
  }, 30000);

  it("hub.net: the hub's received messages reach the program; the manifest goes up for the project scope", async () => {
    const { t } = await hub();
    t.evalHandler = (e) => (e === "hub.net.name()" ? "'Rex'" : "None");
    project([
      "import hub, time",
      "got = []",
      "hub.net.on('go', lambda v, s: got.append((v, s)))",
      "print('ready')",
      "for _ in range(400):",
      "    if got:",
      "        break",
      "    time.sleep_ms(5)",
      "print('got', got)",
    ].join("\n") + "\n");
    expect(await runProject()).toBe(true);
    await vi.waitFor(() => expect(consoleText("out")).toContain("ready"), { timeout: 20000 });
    // [dir 1 = received][peer "Bolt"][name "go"][Int 5]
    t.emitNet(Uint8Array.of(1, 4, ...new TextEncoder().encode("Bolt"), 2, ...new TextEncoder().encode("go"), 0, 0, 0, 0, 5));
    await vi.waitFor(() => expect(t.liveSessionEnd).not.toBeNull(), { timeout: 20000 });
    expect(consoleText("out")).toContain("got [(5, 'Bolt')]");
    // Only the manifest was uploaded (the hub finds its project by it).
    expect(Object.keys(t.files)).toEqual(["/sd/live_test/b2op-project.json"]);
  }, 30000);

  it("explains when the hub firmware can't run live programs", async () => {
    await hub({ protoVer: 0x01060000 });
    project("print(1)\n");
    expect(await runProject()).toBe(false);
    expect(alerts).toEqual(["The hub can't run live programs"]);
  });
});
