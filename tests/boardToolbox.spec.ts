import { describe, expect, it } from "vitest";
import { buildToolbox } from "../src/blocks/toolbox";
import { boardWarning, missingFeatures, type ToolboxBoard } from "../src/blocks/boardFeatures";
import { B2OP_HUB_PROFILE, GENERIC_ESP32S3_N32R8V_PROFILE, GENERIC_ESP32S3_PROFILE, boardProfile, profileFor } from "../src/device/boards";
import { effectiveBoard } from "../src/device/projectBoard";
import { newMultiFileProject } from "../src/project/format";

type Item = { kind: string; name?: string; type?: string; contents?: Item[] };

const asBoard = (p: typeof B2OP_HUB_PROFILE): ToolboxBoard => ({ label: p.label, features: p.features, pins: p.pins });
const categories = (tb: { contents: object[] }) => (tb.contents as Item[]).filter((c) => c.kind === "category").map((c) => c.name);
const blocksIn = (tb: { contents: object[] }, name: string) =>
  ((tb.contents as Item[]).find((c) => c.name === name)?.contents ?? []).map((b) => b.type);

describe("toolbox per board", () => {
  it("B2OP Hub offers the full toolbox except Pins (no free GPIOs)", () => {
    const all = buildToolbox(true, null);
    const hub = buildToolbox(true, asBoard(B2OP_HUB_PROFILE));
    expect(categories(all)).toContain("Pins");
    expect(hub.contents).toEqual((all.contents as Item[]).filter((c) => c.name !== "Pins"));
  });

  it("Generic ESP32-S3 has the Pins menu with pin pickers", () => {
    const tb = buildToolbox(false, asBoard(GENERIC_ESP32S3_PROFILE));
    expect(blocksIn(tb, "Pins")).toEqual(["pin_write", "pin_write_value", "pin_toggle", "pin_input_mode", "pin_read", "pin_analog_read", "pin_pwm", "pin_pwm_off"]);
    const pins = (tb.contents as Item[]).find((c) => c.name === "Pins")!.contents as unknown as { type: string; inputs?: Record<string, { shadow: { type: string } }> }[];
    expect(pins.find((b) => b.type === "pin_write")?.inputs?.PIN.shadow.type).toBe("pin_number");
    expect(pins.find((b) => b.type === "pin_analog_read")?.inputs?.PIN.shadow.type).toBe("pin_number_adc");
  });

  it("Generic ESP32-S3 drops hub, motor, sensor, screen and scene menus", () => {
    const tb = buildToolbox(true, asBoard(GENERIC_ESP32S3_PROFILE));
    const names = categories(tb);
    for (const gone of ["Motor", "Sensor", "Screen", "Scenes"]) expect(names).not.toContain(gone);
    expect(names).toEqual(expect.arrayContaining(["Pins", "NeoPixel", "Remote", "Messages", "Control", "Logic", "Math", "Text", "Lists", "Variables", "Functions"]));
    // Hub keeps only what needs no hub hardware (stopping message scripts, log level); no LED, buttons, IMU, power, LCD.
    expect(blocksIn(tb, "Hub")).toEqual(["hub_stop_callbacks", "hub_log_level"]);
    expect(blocksIn(tb, "Control")).toContain("when_program_starts");
  });

  it("Generic ESP32-S3 N32R8V has the generic toolbox, with its own pin labels", () => {
    expect(profileFor("Generic ESP32-S3 N32R8V", "v1.0.0")).toBe(GENERIC_ESP32S3_N32R8V_PROFILE);
    const n32 = boardProfile("Generic ESP32-S3 N32R8V")!;
    expect(n32.ports).toEqual([]); // not the B2OP layout unknown models get
    const strip = (tb: { contents: object[] }) => JSON.stringify(tb.contents);
    expect(strip(buildToolbox(true, asBoard(n32)))).toBe(strip(buildToolbox(true, asBoard(GENERIC_ESP32S3_PROFILE))));
    expect(n32.pins.find((p) => p.gpio === 48)?.label).toBe("1.8V");
    expect(n32.pins.find((p) => p.gpio === 38)?.label).toBe("RGB LED");
  });

  it("a board with no hub blocks at all has no Hub menu", () => {
    const tb = buildToolbox(false, asBoard({ ...GENERIC_ESP32S3_PROFILE, features: [] }));
    expect(categories(tb)).not.toContain("Hub"); // log level is advanced
    expect(categories(tb)).not.toContain("Messages"); // firmware without hub.net
  });
});

describe("board warnings", () => {
  const generic = asBoard(GENERIC_ESP32S3_PROFILE);
  it("names what the board lacks", () => {
    expect(missingFeatures("motor_start_speed", generic)).toEqual(["lpf2"]);
    expect(boardWarning("motor_start_speed", generic)).toBe("Generic ESP32-S3 has no motor / sensor ports: this block won't work on it.");
    expect(boardWarning("color_literal", generic)).toMatch(/has no hub LED/);
    expect(boardWarning("controls_if", generic)).toBeNull();
    expect(boardWarning("motor_start_speed", null)).toBeNull();
  });

  it("color values work with either a hub LED or a screen", () => {
    expect(missingFeatures("color_literal", { label: "x", features: ["lcd"], pins: [] })).toEqual([]);
  });
});

describe("effective board of a file", () => {
  const hub = { ...B2OP_HUB_PROFILE };
  const s3 = { ...GENERIC_ESP32S3_PROFILE };

  it("file board → project board → sole connected type → B2OP Hub", () => {
    const p = newMultiFileProject("P");
    expect(effectiveBoard(p, "main.py", []).source).toBe("default");
    expect(effectiveBoard(p, "main.py", []).modelName).toBe("B2OP Hub");
    expect(effectiveBoard(p, "main.py", [s3, s3])).toMatchObject({ source: "connected", modelName: "Generic ESP32-S3" });
    expect(effectiveBoard(p, "main.py", [s3, hub]).source).toBe("default"); // two types: no guess

    p.settings = { ...p.settings, board: "Generic ESP32-S3" };
    expect(effectiveBoard(p, "main.py", [hub])).toMatchObject({ source: "project", modelName: "Generic ESP32-S3" });

    p.settings = { ...p.settings, fileBoards: { "main.py": "B2OP Hub" } };
    expect(effectiveBoard(p, "main.py", [])).toMatchObject({ source: "file", modelName: "B2OP Hub" });
    expect(effectiveBoard(p, "lib.py", []).source).toBe("project");
  });

  it("prefers a connected device's profile; an unknown model has none", () => {
    const p = newMultiFileProject("P");
    const live = { ...s3, pins: [] };
    expect(effectiveBoard(p, null, [live]).profile).toBe(live);
    p.settings = { ...p.settings, board: "Never Seen" };
    expect(effectiveBoard(p, null, []).profile).toBeNull();
  });
});
