import { describe, expect, it, beforeEach } from "vitest";
import * as Blockly from "blockly/core";
import { registerAllBlocks } from "../src/blocks";
import { workspaceToPython } from "../src/codegen/pythonGen";
import { generate, pythonToBlocks, translationHasRaw, translationToWorkspace, type BlockSpec } from "../src/codegen/pythonToBlocks";
import { walkSpecs } from "../src/codegen/pythonToBlocks/helpers";
import { checkTranslation } from "../src/codegen/translate";
import { setRemoteSymbols } from "../src/remote/registry";
import { setScenes } from "../src/scene/registry";
import { setProjectHubNames } from "../src/blocks/netHubs";
import { buildToolbox } from "../src/blocks/toolbox";
import { B2OP_HUB_PROFILE } from "../src/device/boards";
import { decodeNet, formatNetValue } from "../src/device/protocol";
import { connect, disconnectAll } from "../src/run/connections";
import type { MockTransport } from "../src/device/sim/mockHub";
import { useApp } from "../src/state/store";

beforeEach(() => {
  registerAllBlocks();
  setRemoteSymbols([]);
  setScenes([]);
  setProjectHubNames([]);
});

function py(blocks: object[]): string {
  const ws = new Blockly.Workspace();
  try {
    Blockly.serialization.workspaces.load({ blocks: { languageVersion: 0, blocks } }, ws);
    return workspaceToPython(ws);
  } finally {
    ws.dispose();
  }
}

const start = (inner: object) => ({ type: "when_program_starts", inputs: { DO: { block: inner } } });
const num = (n: number) => ({ shadow: { type: "math_number", fields: { NUM: n } } });

function types(t: ReturnType<typeof pythonToBlocks>): string[] {
  const out: string[] = [];
  const all = [t.main, ...t.netHats.map((h) => h.chain)];
  for (const c of all) for (const b of walkSpecs(c as BlockSpec | undefined)) out.push(b.type);
  return out;
}

describe("message blocks → Python", () => {
  it("sends to every hub or one hub, with and without a value", () => {
    const code = py([start({
      type: "net_send", fields: { NAME: "go", TO: "" },
      next: { block: { type: "net_send_value", fields: { NAME: "speed", TO: "Rex" }, inputs: { VALUE: num(50) } } },
    })]);
    expect(code).toContain("import hub");
    expect(code).toContain("hub.net.send('go')");
    expect(code).toContain("hub.net.send('speed', 50, to='Rex')");
  });

  it("writes the receive hat as a decorated handler with value and sender", () => {
    const code = py([{
      type: "net_on_message", fields: { NAME: "go" },
      inputs: { DO: { block: { type: "text_print", inputs: { TEXT: { block: { type: "net_message_sender" } } },
        next: { block: { type: "text_print", inputs: { TEXT: { block: { type: "net_message_value" } } } } } } } },
    }]);
    expect(code).toContain("@hub.net.on('go')\ndef _on_msg_go(msg_value, msg_sender):\n    print(msg_sender)\n    print(msg_value)");
  });

  it("polls, waits and names", () => {
    const code = py([start({
      type: "controls_if", inputs: { IF0: { block: { type: "net_received", fields: { NAME: "go" } } },
        DO0: { block: { type: "text_print", inputs: { TEXT: { block: { type: "net_last_value", fields: { NAME: "go" } } } } } } },
      next: { block: { type: "net_wait", fields: { NAME: "ready" },
        next: { block: { type: "text_print", inputs: { TEXT: { block: { type: "net_hub_name" } } },
          next: { block: { type: "text_print", inputs: { TEXT: { block: { type: "net_wait_timeout", fields: { NAME: "x" }, inputs: { MS: num(500) } } } } } } } } } },
    })]);
    expect(code).toContain("if hub.net.received('go'):\n    print(hub.net.last('go'))");
    expect(code).toContain("hub.net.wait('ready')");
    expect(code).toContain("print(hub.net.name())");
    expect(code).toContain("print(hub.net.wait('x', 500))");
  });
});

describe("Python → message blocks", () => {
  const src = [
    "import hub",
    "",
    "@hub.net.on(\"ping\")",
    "def on_ping(msg_value, msg_sender):",
    "    hub.net.send(\"pong\", msg_value, to=msg_sender)",
    "",
    "hub.net.send(\"hello\")",
    "hub.net.send(\"go\", 5, to=\"Bolt\")",
    "if hub.net.received(\"go\"):",
    "    print(hub.net.last(\"go\"))",
    "hub.net.wait(\"ready\")",
    "",
  ].join("\n");

  it("translates sends, polls, waits and the receive hat into blocks", () => {
    const t = pythonToBlocks(src);
    expect(t.netHats.map((h) => h.msg)).toEqual(["ping"]);
    // `to=msg_sender` is an expression: the hub field only takes names, so that one send stays raw Python.
    expect(types(t)).toEqual(expect.arrayContaining(["net_send", "net_send_value", "net_received", "net_last_value", "net_wait"]));
    const sends = [...walkSpecs(t.main)].filter((b) => b.type.startsWith("net_send"));
    expect(sends.map((b) => b.fields)).toEqual([{ NAME: "hello", TO: "" }, { NAME: "go", TO: "Bolt" }]);
  });

  it("round-trips a handler using the message value and sender", async () => {
    const s = [
      "import hub",
      "",
      "@hub.net.on(\"go\")",
      "def on_go(msg_value, msg_sender):",
      "    print(msg_sender)",
      "    hub.net.send(\"done\", msg_value, to=\"Rex\")",
      "",
    ].join("\n");
    const t = pythonToBlocks(s);
    expect(translationHasRaw(t)).toBe(false);
    expect(types(t)).toEqual(expect.arrayContaining(["net_message_sender", "net_message_value", "net_send_value"]));
    const out = generate(translationToWorkspace(t));
    expect(out).toContain("def on_go(msg_value, msg_sender):");
    expect((await checkTranslation(s)).roundTripOk).toBe(true);
  });

  it("leaves a handler with other parameter names as Python", () => {
    const t = pythonToBlocks("import hub\n@hub.net.on(\"go\")\ndef f(v, who):\n    print(v)\n");
    expect(t.netHats).toEqual([]);
  });
});

describe("Messages toolbox", () => {
  const cats = (tb: { contents: object[] }) => tb.contents.map((c) => (c as { name?: string }).name).filter(Boolean);

  it("is offered on boards with the net feature only", () => {
    const hub = { label: "B2OP Hub", features: B2OP_HUB_PROFILE.features, pins: [] };
    expect(cats(buildToolbox(false, hub))).toContain("Messages");
    expect(cats(buildToolbox(false, { ...hub, features: hub.features.filter((f) => f !== "net") }))).not.toContain("Messages");
  });

  it("offers the project's hubs as targets and keeps unknown names", () => {
    setProjectHubNames(["Rex", "Bolt"]);
    const ws = new Blockly.Workspace();
    try {
      const b = ws.newBlock("net_send");
      const f = b.getField("TO") as Blockly.FieldDropdown;
      expect(f.getOptions(false).map((o) => o[1])).toEqual(["", "Bolt", "Rex"]);
      b.setFieldValue("Away", "TO");
      expect(b.getFieldValue("TO")).toBe("Away");
      expect(f.getOptions(false).map((o) => o[1])).toContain("Away");
    } finally {
      ws.dispose();
    }
  });
});

describe("NET frames", () => {
  const enc = new TextEncoder();
  const str = (s: string) => { const b = enc.encode(s); return [b.length, ...b]; };

  it("decodes sent and received messages", () => {
    expect(decodeNet(Uint8Array.of(0, ...str(""), ...str("go"), 4))).toEqual({ received: false, peer: "", name: "go", value: null });
    expect(decodeNet(Uint8Array.of(1, ...str("Rex"), ...str("speed"), 0, 0, 0, 0, 50))).toEqual({ received: true, peer: "Rex", name: "speed", value: 50 });
    expect(decodeNet(Uint8Array.of(1, ...str("Rex"), ...str("t"), 3, ...str("hi")))?.value).toBe("hi");
    expect(decodeNet(Uint8Array.of(1, ...str("Rex"), ...str("b"), 2, 1))?.value).toBe(true);
    expect(decodeNet(Uint8Array.of(1, ...str("Rex"), ...str("x"), 9))).toBeNull();
    expect(decodeNet(Uint8Array.of(1, 5, 0x41))).toBeNull();
  });

  it("formats values like Python prints them", () => {
    expect([null, true, 3, 1.5, "go"].map(formatNetValue)).toEqual(["None", "True", "3", "1.5", "\"go\""]);
  });
});

describe("NET frames in the console", () => {
  it("logs messages the hub's program sends and receives", async () => {
    const key = (await connect({ kind: "mock", mock: { chipId: "00000000000A" } }))!;
    try {
      const transport = useApp.getState().devices[key].handle.transport as MockTransport;
      const enc = new TextEncoder();
      const str = (s: string) => { const b = enc.encode(s); return [b.length, ...b]; };
      useApp.getState().clearConsole();
      transport.emitNet(Uint8Array.of(0, ...str("Bolt"), ...str("go"), 0, 0, 0, 0, 5));
      transport.emitNet(Uint8Array.of(1, ...str("Bolt"), ...str("done"), 4));
      transport.emitNet(Uint8Array.of(0, ...str(""), ...str("hi"), 4));
      const lines = useApp.getState().console.filter((e) => e.deviceKey === key).map((e) => e.text);
      expect(lines).toEqual(["[message → Bolt: go = 5]\n", "[message ← Bolt: done]\n", "[message → every hub: hi]\n"]);
    } finally {
      await disconnectAll();
    }
  });
});
