import { describe, expect, it, beforeEach } from "vitest";
import * as Blockly from "blockly/core";
import { readFileSync, readdirSync, statSync } from "node:fs";
import { join } from "node:path";
import { registerAllBlocks } from "../src/blocks";
import { workspaceToPython } from "../src/codegen/pythonGen";
import {
  type BlockSpec,
  generate,
  isBoilerplate,
  pythonToBlocks,
  translationHasRaw,
  translationToWorkspace,
} from "../src/codegen/pythonToBlocks";
import { walkSpecs } from "../src/codegen/pythonToBlocks/helpers";
import { parsePython } from "../src/codegen/pythonToBlocks/parser";
import { getTemplates } from "../src/codegen/pythonToBlocks/templates";
import { checkTranslation, sameProgram, samePython } from "../src/codegen/translate";
import { setRemoteSymbols } from "../src/remote/registry";
import { setScenes } from "../src/scene/registry";
import { RemoteType } from "../src/device/protocol";

function translate(source: string): BlockSpec | undefined {
  return pythonToBlocks(source).main;
}

beforeEach(() => {
  registerAllBlocks();
  setRemoteSymbols([]);
  setScenes([]);
});

function underHat(chain: BlockSpec | undefined): object {
  const hat: Record<string, unknown> = { type: "when_program_starts" };
  if (chain) hat.inputs = { DO: { block: chain } };
  return { blocks: { languageVersion: 0, blocks: [hat] } };
}

function makeWorkspace(state: object): Blockly.Workspace {
  const ws = new Blockly.Workspace();
  Blockly.serialization.workspaces.load(state, ws);
  return ws;
}

/** Collect block types along the `.next` chain. */
function chainTypes(spec: BlockSpec | undefined): string[] {
  const out: string[] = [];
  for (let cur = spec; cur; cur = cur.next?.block) out.push(cur.type);
  return out;
}

function allTypes(spec: BlockSpec | undefined): string[] {
  return [...walkSpecs(spec)].map((b) => b.type);
}

/** Round-trip: workspace → python → blocks → python. */
function roundTrip(chain: BlockSpec): { first: string; second: string } {
  const ws1 = makeWorkspace(underHat(chain));
  const first = workspaceToPython(ws1);
  const ws2 = makeWorkspace(underHat(translate(first)));
  const second = workspaceToPython(ws2);
  return { first, second };
}

function regen(source: string): string {
  return generate(translationToWorkspace(pythonToBlocks(source)));
}

describe("parser", () => {
  it("keeps statements it can't model as Raw, with their blocks", () => {
    const src = "class A:\n    # c\n    x = 1\ny = 2\n";
    const m = parsePython(src);
    expect(m.body.map((s) => s.kind)).toEqual(["Raw", "Assign"]);
  });

  it("collects comments above and after statements", () => {
    const m = parsePython("# above\nx = 1  # after\n# end\n");
    expect(m.body[0].comments).toEqual(["above"]);
    expect(m.body[0].trailing).toBe("after");
    expect(m.body[1]).toMatchObject({ kind: "Comment", comments: ["end"] });
  });

  it("makes a statement raw when a comment sits inside its expression", () => {
    expect(parsePython("z = (1 +  # inner\n     2)\n").body[0].kind).toBe("Raw");
  });

  it("parses for targets without treating `in` as a comparison", () => {
    const s = parsePython("for i in range(3):\n    pass\n").body[0];
    expect(s.kind).toBe("For");
  });
});

describe("all blocks round-trip", () => {
  /** A value for an input of `check`. */
  function sample(check: string[] | null): object {
    if (check?.includes("Array")) return { type: "variables_get", fields: { VAR: { id: "L" } } };
    if (check?.includes("Boolean") && !check.includes("Number")) return { type: "logic_boolean", fields: { BOOL: "TRUE" } };
    if (check?.includes("String") && !check.includes("Number")) return { type: "text", fields: { TEXT: "hi" } };
    return { type: "math_number", fields: { NUM: 7 } };
  }

  it("translates every generator pattern back to the same block without raw code", () => {
    const sym = (name: string, type: RemoteType, id: number, role = "control") => ({ name, type, id, role }) as never;
    setRemoteSymbols([sym("speed", RemoteType.Int, 0), sym("lamp", RemoteType.Bool, 1), sym("msg", RemoteType.Str, 2), sym("out", RemoteType.Float, 3, "indicator")]);
    const kinds = ["label", "bar", "arc", "led", "qrcode", "chart", "button", "list", "roller", "dropdown", "slider", "checkbox", "switch", "tabview", "textarea", "panel"];
    setScenes([{ module: "menu", fileId: "menu.py", path: "menu.py", widgets: kinds.map((k, i) => ({ name: `${k}${i}`, kind: k })) } as never]);
    const failures: string[] = [];
    const templates = getTemplates().templates;
    expect(templates.length).toBeGreaterThan(300);
    for (const t of templates) {
      const inputs: Record<string, unknown> = {};
      for (const info of t.valueInputs.values()) inputs[info.input] = { block: sample(info.check) };
      for (const name of t.stmtInputs) inputs[name] = { block: { type: "hub_imu_reset" } };
      const fields: Record<string, unknown> = { ...t.fields };
      for (const [f, k] of t.fieldCaptures) fields[f] = k === "variable" ? { id: t.varTypes.has(f) ? "s" : "v" } : k === "number" ? 3 : "abc";
      const block: Record<string, unknown> = { type: t.type, fields, inputs };
      if (t.extraState !== undefined) block.extraState = t.extraState;
      const body = t.expr ? { type: "text_print", inputs: { TEXT: { block } } } : block;
      const py = generate({ ...underHat(body as BlockSpec), variables: [{ name: "L", id: "L" }, { name: "v", id: "v" }, { name: "s", id: "s", type: "NeoPixel" }] });
      const tr = pythonToBlocks(py);
      const back = generate(translationToWorkspace(tr));
      if (translationHasRaw(tr) || !samePython(back, py)) failures.push(`${t.type} ${JSON.stringify(t.fields)}\n${py}---\n${back}`);
    }
    expect(failures).toEqual([]);
    // Hundreds of generate → parse → generate rounds: seconds even when the machine is idle.
  }, 30_000);
});

describe("examples", () => {
  const files = (dir: string): string[] =>
    readdirSync(dir).flatMap((f) => {
      const p = join(dir, f);
      return statSync(p).isDirectory() ? files(p) : p.endsWith(".py") ? [p] : [];
    });

  it("translates every example without losing code", () => {
    const lossy: string[] = [];
    for (const f of files("public/examples")) {
      const src = readFileSync(f, "utf8");
      const out = regen(src);
      // Device aliases come back under the handle's name: compare the others.
      if (/\.device\(devices\./m.test(src)) continue;
      if (!sameProgram(out, src, isBoilerplate)) lossy.push(f);
    }
    expect(lossy).toEqual([]);
  });
});

describe("device handles", () => {
  it("translates generated typed handles", () => {
    const src = "import hub, lpf2\nfrom lpf2 import devices\nmotor_a = hub.ports.A.device(devices.encoder_motor)\nmotor_a.startPower(50)\n";
    expect(chainTypes(translate(src))).toEqual(["motor_start_power"]);
    expect(samePython(regen(src), src)).toBe(true);
  });

  it("migrates the older isinstance / raise TypeError setup", () => {
    const src = [
      "import hub, lpf2",
      "from lpf2 import devices",
      "dev_a = hub.ports.A.device()",
      "if not isinstance(dev_a, devices.encoder_motor):",
      '    raise TypeError("Port A: expected motor")',
      "dev_a.startPower(50)",
      "",
    ].join("\n");
    expect(chainTypes(translate(src))).toEqual(["motor_start_power"]);
    expect(regen(src)).not.toContain("raise");
    expect(regen(src)).toContain("motor_a.startPower(50)");
  });

  it("follows user aliases of a typed handle", () => {
    const src = "import hub\nfrom lpf2 import devices\nm = hub.ports.B.device(devices.distance_sensor)\nprint(m.getDistance())\n";
    const main = translate(src);
    expect(allTypes(main)).toContain("distance_get");
    expect(regen(src)).not.toContain("m = ");
  });

  it("keeps an alias that raw code still uses", () => {
    const src = "import hub\nfrom lpf2 import devices\nm = hub.ports.A.device(devices.encoder_motor)\nm.startPower(10)\nprint(m.name())\n";
    const out = regen(src);
    expect(out).toContain("m = hub.ports.A.device(devices.encoder_motor)");
    expect(out).toContain("motor_a.startPower(10)");
  });
});

describe("imports", () => {
  it("keeps imports no block provides as import blocks", () => {
    const src = "import ticker\nfrom machine import Pin\nimport hub, lpf2\nhub.imu.reset()\np = Pin(5)\n";
    const main = translate(src);
    expect(chainTypes(main).slice(0, 2)).toEqual(["python_import", "python_import"]);
    const out = regen(src);
    expect(out).toContain("import ticker");
    expect(out).toContain("from machine import Pin");
    expect(out.match(/import hub, lpf2/g)?.length).toBe(1);
  });

  it("matches blocks through import aliases and drops the redundant alias", () => {
    const src = "import time as t\nfrom time import sleep\nfrom lpf2 import color\nimport hub\nhub.led.setColorIdx(color.RED)\nt.sleep(1)\nsleep(2)\n";
    expect(chainTypes(translate(src))).toEqual(["hub_led_color", "hub_wait", "hub_wait"]);
    const out = regen(src);
    expect(out).not.toMatch(/as t|from time|from lpf2 import color/);
  });

  it("keeps an alias import raw code uses", () => {
    const src = "import time as t\nt.sleep(1)\nt.sleep_ms(5)\n";
    const out = regen(src);
    expect(out).toContain("import time as t");
    expect(out).toContain("time.sleep(1)");
    expect(out).toContain("t.sleep_ms(5)");
  });

  it("keeps a variable declaration only raw code uses", () => {
    const out = regen("x = None\nprint(x[1:2:3])\n");
    expect(out).toContain("x = None");
  });
});

describe("statements and expressions", () => {
  it("puts unknown values in raw value blocks inside real blocks", () => {
    const src = "import hub, lpf2\nfrom lpf2 import devices\nmotor_a = hub.ports.A.device(devices.encoder_motor)\nmotor_a.startSpeed(f(x) + 1)\n";
    const types = allTypes(translate(src));
    expect(types).toContain("motor_start_speed");
    expect(types).toContain("raw_python_expr");
  });

  it("keeps unparsable statements raw and translates the rest", () => {
    const src = "import hub\ntry:\n    hub.imu.reset()\nexcept Exception:\n    pass\nhub.imu.reset()\n";
    expect(chainTypes(translate(src)).slice(-2)).toEqual(["raw_python", "hub_imu_reset"]);
    expect(regen(src)).toContain("try:\n    hub.imu.reset()\nexcept Exception:\n    pass");
  });

  it("keeps comments as block comments", async () => {
    const src = "import hub, lpf2\n# reset first\nhub.imu.reset()\n";
    const main = translate(src);
    expect(main?.icons?.comment?.text).toBe("reset first");
    expect((await checkTranslation(src)).roundTripOk).toBe(true);
  });

  it("translates if / elif / else", () => {
    const src = "x = 1\nif x > 1:\n    print('a')\nelif x < 0:\n    print('b')\nelse:\n    print('c')\n";
    const ifBlock = translate(src)!.next!.block;
    expect(ifBlock.type).toBe("controls_if");
    expect(ifBlock.extraState).toEqual({ elseIfCount: 1, hasElse: true });
    expect(samePython(regen(src), src)).toBe(true);
  });

  it("translates for loops: literal ranges, repeat, for each", () => {
    expect(translate("for i in range(1, 11):\n    print(i)\n")?.type).toBe("controls_for");
    expect(translate("for count in range(5):\n    print(1)\n")?.type).toBe("controls_repeat_ext");
    const each = translate("n = 3\nfor i in range(n):\n    print(i)\n")!.next!.block;
    expect(each.type).toBe("controls_forEach");
    expect(samePython(regen("n = 3\nfor i in range(n):\n    print(i)\n"), "n = 3\nfor i in range(n):\n    print(i)\n")).toBe(true);
  });

  it("translates functions to procedures", () => {
    const src = "def double(v):\n    return v * 2\n\n\nprint(double(3))\n";
    const t = pythonToBlocks(src);
    expect(t.procedures.map((p) => p.type)).toEqual(["procedures_defreturn"]);
    expect(allTypes(t.main)).toContain("procedures_callreturn");
  });

  it("keeps a button handler's locals local, as variables", async () => {
    const src = "import hub\n@hub.buttons.on(\"up\")\ndef up():\n    n = 0\n    print(n)\n\n\n@hub.buttons.on(\"down\")\ndef down():\n    n = 1\n";
    const t = pythonToBlocks(src);
    expect(t.buttonHats.map((h) => allTypes(h.chain)[0])).toEqual(["variables_set", "variables_set"]);
    const out = regen(src);
    expect(out).not.toMatch(/global/);
    expect((await checkTranslation(src)).roundTripOk).toBe(true);
  });

  it("round-trips button handlers with their names, globals and position", async () => {
    const src = [
      "import hub",
      "count = 0",
      "",
      "@hub.buttons.on(\"center\")",
      "def on_press():",
      "    global count",
      "    count += 1",
      "    step = count * 2",
      "    print(step)",
      "",
      "print(count)",
      "",
    ].join("\n");
    const out = regen(src);
    expect(out).toContain("def on_press():");
    expect(out).toMatch(/global count\n/);
    expect(out).toContain("count += 1");
    expect((await checkTranslation(src)).roundTripOk).toBe(true);
  });

  it("round-trips procedures with locals and globals", async () => {
    const src = [
      "total = 0",
      "",
      "def add(v):",
      "    global total",
      "    doubled = v * 2",
      "    total = total + doubled",
      "    return doubled",
      "",
      "print(add(3))",
      "",
    ].join("\n");
    const t = pythonToBlocks(src);
    expect(t.procedures[0].data).toBe(JSON.stringify({ locals: ["doubled"] }));
    expect((await checkTranslation(src)).roundTripOk).toBe(true);
  });

  it("keeps a global only raw code assigns", () => {
    const src = "import hub\nx = 0\n@hub.buttons.on(\"up\")\ndef up():\n    global x\n    try:\n        x = 1\n    except Exception:\n        pass\n";
    expect(regen(src)).toMatch(/def up\(\):\n    global x\n    try:/);
  });

  it("drops a redundant global statement in a handler", () => {
    const src = "import hub\nflag = False\n@hub.buttons.on(\"center\")\ndef stop():\n    print(1)\n    global flag\n    flag = True\n";
    expect(regen(src).match(/global/g)?.length).toBe(1);
  });

  it("marks loops without a screen update when the blocks use LVGL", () => {
    const src = "import hub, lpf2\nimport lvgl as lv\n_scr = lv.screen_active()\n_scr.clean()\nwhile not hub.buttons.center():\n    hub.imu.reset()\n";
    const loop = translate(src)!.next!.block;
    expect(loop.type).toBe("controls_whileUntil");
    expect(chainTypes(loop.inputs!.DO.block)).toEqual(["hub_imu_reset", "lvgl_no_screen_update"]);
    expect(regen(src)).not.toContain("timer_handler");
  });

  it("translates list indexes the generator folds (1-based → 0-based)", () => {
    const src = "L = [1, 2, 3]\nprint(L[6])\n";
    expect(translationHasRaw(pythonToBlocks(src))).toBe(false);
    expect(samePython(regen(src), src)).toBe(true);
  });

  it("ignores the version tag older editors wrote", () => {
    expect(chainTypes(translate("# b2op-hub-blocks v2.0.0\nimport hub, lpf2\nhub.exit()\n"))).toEqual(["hub_quit"]);
  });

  it("returns undefined main for empty source", () => {
    expect(translate("")).toBeUndefined();
  });
});

describe("round-trip (blocks → python → blocks → python)", () => {
  it("preserves motor_start_power exactly", () => {
    const { first, second } = roundTrip({
      type: "motor_start_power",
      fields: { PORT: "A" },
      inputs: { POWER: { block: { type: "math_number", fields: { NUM: 50 } } } },
    });
    expect(second).toBe(first);
  });

  it("preserves motor_stop exactly", () => {
    const { first, second } = roundTrip({
      type: "motor_stop",
      fields: { PORT: "B" },
    });
    expect(second).toBe(first);
  });

  it("preserves basic_motor_power exactly", () => {
    const { first, second } = roundTrip({
      type: "basic_motor_power",
      fields: { PORT: "C" },
      inputs: { POWER: { block: { type: "math_number", fields: { NUM: 75 } } } },
    });
    expect(second).toBe(first);
  });

  it("preserves motor_run_for_degrees exactly", () => {
    const { first, second } = roundTrip({
      type: "motor_run_for_degrees",
      fields: { PORT: "A" },
      inputs: {
        DEG: { block: { type: "math_number", fields: { NUM: 360 } } },
        SPEED: { block: { type: "math_number", fields: { NUM: 50 } } },
      },
    });
    expect(second).toBe(first);
  });

  it("preserves motor_set_acc_time exactly", () => {
    const { first, second } = roundTrip({
      type: "motor_set_acc_time",
      fields: { PORT: "A", PROFILE: "1" },
      inputs: { MS: { block: { type: "math_number", fields: { NUM: 500 } } } },
    });
    expect(second).toBe(first);
  });

  it("preserves color_set_light exactly", () => {
    const { first, second } = roundTrip({
      type: "color_set_light",
      fields: { PORT: "D" },
      inputs: {
        L1: { block: { type: "math_number", fields: { NUM: 10 } } },
        L2: { block: { type: "math_number", fields: { NUM: 20 } } },
        L3: { block: { type: "math_number", fields: { NUM: 30 } } },
      },
    });
    expect(second).toBe(first);
  });

  it("preserves distance_set_light exactly", () => {
    const { first, second } = roundTrip({
      type: "distance_set_light",
      fields: { PORT: "B" },
      inputs: {
        L1: { block: { type: "math_number", fields: { NUM: 10 } } },
        L2: { block: { type: "math_number", fields: { NUM: 20 } } },
        L3: { block: { type: "math_number", fields: { NUM: 30 } } },
        L4: { block: { type: "math_number", fields: { NUM: 40 } } },
      },
    });
    expect(second).toBe(first);
  });

  it("preserves hub_led_color exactly", () => {
    const { first, second } = roundTrip({
      type: "hub_led_color",
      inputs: { COLOR: { shadow: { type: "color_literal", fields: { COLOR: "RED" } } } },
    });
    expect(first).toContain("hub.led.setColorIdx(lpf2.color.RED)");
    expect(second).toBe(first);
  });

  it("preserves hub_led_rgb exactly", () => {
    const { first, second } = roundTrip({
      type: "hub_led_rgb",
      inputs: {
        R: { block: { type: "math_number", fields: { NUM: 10 } } },
        G: { block: { type: "math_number", fields: { NUM: 20 } } },
        B: { block: { type: "math_number", fields: { NUM: 30 } } },
      },
    });
    expect(second).toBe(first);
  });

  it("preserves a mixed motor + sensor chain exactly", () => {
    const chain: BlockSpec = {
      type: "motor_start_speed",
      fields: { PORT: "A" },
      inputs: { SPEED: { block: { type: "math_number", fields: { NUM: 40 } } } },
      next: {
        block: {
          type: "color_set_light",
          fields: { PORT: "B" },
          inputs: {
            L1: { block: { type: "math_number", fields: { NUM: 10 } } },
            L2: { block: { type: "math_number", fields: { NUM: 20 } } },
            L3: { block: { type: "math_number", fields: { NUM: 30 } } },
          },
          next: {
            block: {
              type: "hub_led_color",
              inputs: { COLOR: { shadow: { type: "color_literal", fields: { COLOR: "BLUE" } } } },
            },
          },
        },
      },
    };
    const { first, second } = roundTrip(chain);
    expect(second).toBe(first);
  });
});

describe("Python → Blocks: workspaces Blockly can load", () => {
  /** Translate, load into Blockly (throws on a broken workspace), generate again. */
  const loads = (source: string) => {
    const t = pythonToBlocks(source);
    const ws = translationToWorkspace(t);
    return { t, python: generate(ws), ws: JSON.stringify(ws) };
  };

  it("keeps code after break / continue / quit as Python below them", () => {
    const { python, ws } = loads("x = 0\nwhile x < 3:\n    x += 1\n    break\n    print(x)\nhub.exit()\nprint('never')\n");
    expect(ws).toContain('"type":"raw_python","data":"break","next":{"block":{"type":"text_print"');
    expect(ws).toContain('"type":"raw_python","data":"hub.exit()","next":{"block":{"type":"text_print"');
    expect(python).toContain("    break\n    print(x)\n");
  });

  it("puts values of another type into raw expressions", () => {
    const { t, python } = loads("x = 0\nif 1:\n    x = 2\nwhile 'go':\n    x = 3\nfor y in 5:\n    x = y\nx += 'a'\nx %= True\n");
    const types = allTypes(t.main);
    expect(types.filter((ty) => ty === "raw_python_expr").length).toBe(5);
    expect(python).toContain("if 1:");
    expect(python).toContain("x += 'a'");
  });

  it("puts the screen-update marker before a final break", () => {
    const { python, ws } = loads("import hub, lpf2\nimport lvgl as lv\n\n_scr = lv.screen_active()\n\nx = 0\n_scr.clean()\nwhile x < 3:\n    x += 1\n    break\n");
    expect(ws).toContain('"type":"lvgl_no_screen_update","next"');
    expect(python).not.toContain("timer_handler");
  });
});
