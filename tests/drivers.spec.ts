import { describe, expect, it, vi } from "vitest";
import {
  bleChooserOptions, connectDevice, deviceKey, displayLabel, driversFor, isB2opHandle, latestB2opFirmware,
  pickDriver, registerDriver, serialChooserFilters, type DeviceDriver, type DeviceHandle, type LivePatch,
} from "../src/device/drivers";
import {
  B2OP_HUB_PROFILE, GENERIC_ESP32S3_PROFILE, boardProfile, knownBoards, onBoardCapsChange, profileFor, rememberBoardCaps, withCaps,
} from "../src/device/boards";
import { formatPinList, parseFeatureList, parsePinList } from "../src/device/protocol";
import { MockTransport } from "../src/device/sim/mockHub";
import { B2OP_MFR_COMPANY } from "../src/device/transport/ble";
import { setFirmwareCatalog } from "../src/device/firmwareCatalog";

const enc = new TextEncoder();

async function openMock(opts: ConstructorParameters<typeof MockTransport>[0] = {}, listeners = {}) {
  return connectDevice({ kind: "mock", mock: opts }, { listeners });
}

/** A live-only accessory on a fake "mock" link (test-only driver). */
const accessoryDriver: DeviceDriver = {
  id: "test-accessory",
  label: "Test accessory",
  transports: ["ble"],
  bleFilters: () => [{ namePrefix: "Acc" }],
  bleOptionalServices: ["0000180f-0000-1000-8000-00805f9b34fb"],
  matches: (t) => t.info.name.startsWith("Acc"),
  async open(transport) {
    const h: DeviceHandle = {
      driverId: "test-accessory",
      transport,
      identity: { friendlyName: "", chipId: "", transportName: transport.info.name, model: { name: "Acc", version: "1", fw: "1" } },
      profile: null,
      live: { sections: ["battery"], pushed: false, subscribe: (emit) => { emit({ battery: { mv: 3000, pct: 50 } }); return () => {}; } },
      disconnect: () => transport.disconnect(),
    };
    return h;
  },
};

describe("driver registry", () => {
  it("the B2OP hub driver is registered for every link kind", () => {
    for (const k of ["ble", "serial", "mock"] as const) {
      expect(driversFor(k).map((d) => d.id)).toContain("b2op-hub");
    }
  });

  it("merges BLE chooser filters and services of every BLE driver", () => {
    registerDriver(accessoryDriver);
    const { filters, optionalServices } = bleChooserOptions();
    expect(filters.some((f) => f.manufacturerData?.[0].companyIdentifier === B2OP_MFR_COMPANY)).toBe(true);
    expect(filters).toContainEqual({ namePrefix: "Acc" });
    expect(optionalServices).toEqual(["0000180f-0000-1000-8000-00805f9b34fb"]); // NUS is added by BleTransport
  });

  it("serial chooser accepts any port while a driver has no serial filters", () => {
    expect(serialChooserFilters()).toBeUndefined();
  });

  it("pickDriver asks specific drivers before the catch-all hub driver", () => {
    registerDriver(accessoryDriver);
    const pick = (name: string) => pickDriver({ kind: "ble", info: { name } } as unknown as MockTransport)?.id;
    expect(pick("Acc-1")).toBe("test-accessory");
    expect(pick("Rex")).toBe("b2op-hub");
  });

  it("an accessory handle exposes live data only", async () => {
    const t = new MockTransport();
    await t.connect();
    const h = await accessoryDriver.open(t);
    expect(h.program).toBeUndefined();
    expect(h.files).toBeUndefined();
    expect(h.live?.sections).toEqual(["battery"]);
  });
});

describe("B2OP hub driver", () => {
  it("opens a hub with every facet and its identity", async () => {
    const h = await openMock({ name: "Rex", chipId: "0011223344AA" });
    expect(isB2opHandle(h)).toBe(true);
    expect(h.identity).toMatchObject({
      friendlyName: "Rex", chipId: "0011223344AA", transportName: "MockDevice", transportId: "mock:0011223344AA",
      model: { name: "B2OP Hub", version: "1.0.0", fw: "v1.1.0" }, protocolVersion: 0x01080000,
    });
    expect(h.program && h.files && h.live && h.remote && h.naming && h.firmware).toBeTruthy();
    expect(h.echo).toBeUndefined(); // BLE echo is a USB-link feature
    expect(h.profile).toMatchObject({ id: "b2op-hub", features: [...B2OP_HUB_PROFILE.features, "live"], liveSections: B2OP_HUB_PROFILE.liveSections });
    await h.disconnect();
  });

  it("refuses hubs older than protocol 1.4", async () => {
    await expect(openMock({ protoVer: 0x01030000 })).rejects.toThrow(/too old/);
  });

  it("opens a generic ESP32-S3: pins from HELLO, no live sections", async () => {
    const h = await openMock({ board: "generic" });
    expect(h.profile?.id).toBe("generic-esp32s3");
    expect(h.profile?.features).toEqual(["net", "live"]);
    expect(h.profile?.pins).toEqual(GENERIC_ESP32S3_PROFILE.pins);
    // 1.7 hubs always stream (live-mode programs read it); nothing for the Inspector.
    expect(h.live?.sections).toEqual([]);
    await h.disconnect();
    const old = await openMock({ board: "generic", protoVer: 0x01060000 });
    expect(old.live).toBeUndefined();
    await old.disconnect();
    expect(h.program && h.files).toBeTruthy();
    await h.disconnect();
  });

  it("naming.setName updates the hub and the handle identity", async () => {
    const h = await openMock({ name: "Rex" });
    expect(await h.naming!.setName("Bolt")).toBe("Bolt");
    expect(h.identity.friendlyName).toBe("Bolt");
    await h.disconnect();
  });

  it("routes program events and output to the listeners; own disconnect is not reported as a drop", async () => {
    const onStdout = vi.fn(), onProgramEnd = vi.fn(), onDisconnect = vi.fn();
    const h = await openMock({ stdout: "hi\n", files: { "/sd/a.py": enc.encode("") } }, { onStdout, onProgramEnd, onDisconnect });
    await h.program!.runFile("/sd/a.py");
    await vi.waitFor(() => expect(onProgramEnd).toHaveBeenCalled());
    expect(onStdout).toHaveBeenCalledWith("hi\n");
    await h.disconnect();
    expect(onDisconnect).not.toHaveBeenCalled();
  });

  it("reports a link drop through onDisconnect", async () => {
    const onDisconnect = vi.fn();
    const h = await openMock({}, { onDisconnect });
    await h.transport.disconnect();
    expect(onDisconnect).toHaveBeenCalledOnce();
  });

  it("a link drop tears the client down: no stray pings into a later connection of the same link", async () => {
    vi.useFakeTimers({ toFake: ["setInterval", "clearInterval"] });
    try {
      const onDisconnect = vi.fn(), onProgramEnd = vi.fn();
      const h = await openMock({}, { onDisconnect, onProgramEnd });
      await h.transport.disconnect(); // power loss
      expect(onDisconnect).toHaveBeenCalledOnce();
      // The same BLE device object reconnects (same hub powered back on).
      await h.transport.connect();
      const write = vi.spyOn(h.transport, "write");
      await vi.advanceTimersByTimeAsync(30_000);
      expect(write).not.toHaveBeenCalled();
      expect(onProgramEnd).not.toHaveBeenCalled();
    } finally {
      vi.useRealTimers();
    }
  });

  it("files facet reads and writes the hub file system", async () => {
    const h = await openMock();
    await h.files!.upload("/sd/x.py", enc.encode("x=1"), { policy: { allowRoot: false } });
    expect(await h.files!.readFile("/sd/x.py")).toBe("x=1");
    expect(await h.files!.ls("/sd")).toContainEqual({ name: "x.py", isDir: false });
    await h.disconnect();
  });

  it("hubs without the LIVE stream are polled: buttons, orientation, port types, battery", async () => {
    const h = await openMock({ protoVer: 0x01060000 });
    expect(h.live!.pushed).toBe(false);
    const patches: LivePatch[] = [];
    const stop = h.live!.subscribe((p) => patches.push(p));
    await vi.waitFor(() => expect(patches.some((p) => p.battery)).toBe(true));
    stop();
    const merged = Object.assign({}, ...patches) as LivePatch;
    expect(merged.buttons).toEqual({ center: false, up: false, down: false, left: false, right: false });
    expect(merged.orientation).toBeDefined();
    expect(merged.battery).toEqual({ mv: 8000, pct: 80 });
    expect(patches.filter((p) => p.portTypes).map((p) => Object.keys(p.portTypes!)[0])).toEqual(B2OP_HUB_PROFILE.ports.map((x) => x.name));
    await h.disconnect();
  });

  it("1.7 hubs push: WATCH on first subscriber, snapshot, changes, UNWATCH on the last", async () => {
    const hub = await openMock();
    const t = hub.transport as MockTransport;
    expect(hub.live!.pushed).toBe(true);
    const a: LivePatch[] = [];
    const stopA = hub.live!.subscribe((p) => a.push(p));
    await vi.waitFor(() => expect(a.length).toBeGreaterThan(0));
    expect(t.liveWatching).toBe(true);
    expect(a[0]).toMatchObject({ battery: { mv: 8000, pct: 80, state: 1 }, portTypes: { A: 0, F: 0 } });
    expect(a[0].buttons).toEqual({ center: false, up: false, down: false, left: false, right: false });

    // A second subscriber gets a fresh snapshot (WATCH again).
    const b: LivePatch[] = [];
    const stopB = hub.live!.subscribe((p) => b.push(p));
    await vi.waitFor(() => expect(b.length).toBeGreaterThan(0));

    t.emitLive({ buttons: { mask: 0b10, edges: 0b11 }, portValues: [{ port: 1, mode: 2, values: [90] }], portTypes: new Map([[1, 48]]) });
    await vi.waitFor(() => expect(a.at(-1)?.buttonPresses).toEqual(["center", "up"]));
    expect(a.at(-1)).toMatchObject({ buttons: { up: true, center: false }, sensorValues: { B: [90] }, sensorModes: { B: 2 }, portTypes: { B: 48 } });
    expect(b.at(-1)?.sensorValues).toEqual({ B: [90] });

    stopA();
    expect(t.liveWatching).toBe(true); // b still listens
    stopB();
    await vi.waitFor(() => expect(t.liveWatching).toBe(false));
    await hub.disconnect();
  });
});

describe("firmware lookup", () => {
  const [board, rev, latestFwVersion] = ["B2OP Hub", "v1.1.0", "v2.7.0"];
  setFirmwareCatalog({ [board]: { [rev]: { latestFwVersion, manifestFile: "https://fw.b2op.com/bin/b2op_hub_v1.1.0/v2.7.0/manifest.json" } } });

  it("offers the newest firmware when the hub runs an older one", () => {
    expect(latestB2opFirmware(board, rev, "v0.0.1")).toBe(latestFwVersion);
  });

  it("never for up-to-date, dev builds or unknown boards", () => {
    expect(latestB2opFirmware(board, rev, latestFwVersion)).toBeNull();
    expect(latestB2opFirmware(board, rev, "v0.0.1-dirty")).toBeNull();
    expect(latestB2opFirmware("Nope", "1", "v0.0.1")).toBeNull();
  });
});

describe("board profiles", () => {
  it("matches the hub by model name, falls back otherwise", () => {
    expect(profileFor("B2OP Hub", "1.0.2")).toBe(B2OP_HUB_PROFILE);
    expect(profileFor("Generic ESP32-S3", "v1.0.0")).toBe(GENERIC_ESP32S3_PROFILE);
    expect(profileFor("Other", "1")).toBeNull();
    expect(profileFor("Other", "1", B2OP_HUB_PROFILE)).toBe(B2OP_HUB_PROFILE);
  });

  it("generic ESP32-S3 pins: 0-18, 21, 38-48; ADC on 1-18; strapping 0/3/45/46", () => {
    const pins = GENERIC_ESP32S3_PROFILE.pins;
    expect(pins.map((p) => p.gpio)).toEqual([...Array(19).keys(), 21, ...Array.from({ length: 11 }, (_, i) => 38 + i)]);
    expect(pins.filter((p) => p.adc).map((p) => p.gpio)).toEqual(Array.from({ length: 18 }, (_, i) => i + 1));
    expect(pins.filter((p) => p.strapping).map((p) => p.gpio)).toEqual([0, 3, 45, 46]);
    expect(pins.every((p) => p.pwm)).toBe(true);
  });

  it("withCaps drops live sections the board lacks features for", () => {
    const p = withCaps(B2OP_HUB_PROFILE, { features: ["lpf2", "battery"], pins: [] });
    expect(p.liveSections).toEqual(["battery", "ports"]);
    expect(p.features).toEqual(["lpf2", "battery"]);
  });

  it("remembers HELLO capabilities per model; unknown models get the hub layout", () => {
    expect(boardProfile("Proto X")).toBeNull();
    const changed = vi.fn();
    const off = onBoardCapsChange(changed);
    rememberBoardCaps("Proto X", { features: ["imu"], pins: parsePinList("5:a:LED") });
    rememberBoardCaps("Proto X", { features: ["imu"], pins: parsePinList("5:a:LED") }); // unchanged: no event
    off();
    expect(changed).toHaveBeenCalledTimes(1);
    const p = boardProfile("Proto X")!;
    expect(p).toMatchObject({ modelName: "Proto X", label: "Proto X", features: ["imu"], liveSections: ["orientation"] });
    expect(p.pins).toEqual([{ gpio: 5, adc: true, pwm: false, strapping: false, label: "LED" }]);
    expect(knownBoards().map((b) => b.modelName)).toEqual(["B2OP Hub", "Generic ESP32-S3", "Generic ESP32-S3 N32R8V", "Proto X"]);
    // A cached HELLO overrides a built-in board's defaults.
    rememberBoardCaps("Generic ESP32-S3", { features: [], pins: parsePinList("2:p:") });
    expect(boardProfile("Generic ESP32-S3")?.pins.map((x) => x.gpio)).toEqual([2]);
  });
});

describe("HELLO capability strings", () => {
  it("parses features: trims, dedups, drops empties", () => {
    expect(parseFeatureList("")).toEqual([]);
    expect(parseFeatureList("lpf2, lcd,,lpf2,future")).toEqual(["lpf2", "lcd", "future"]);
  });

  it("parses pins: caps letters, labels, skips malformed / duplicate entries", () => {
    expect(parsePinList("")).toEqual([]);
    expect(parsePinList("0:ps:BOOT,1:apx:,x:a:,1:p:,-2:a:,48:p:RGB LED")).toEqual([
      { gpio: 0, adc: false, pwm: true, strapping: true, label: "BOOT" },
      { gpio: 1, adc: true, pwm: true, strapping: false, label: "" },
      { gpio: 48, adc: false, pwm: true, strapping: false, label: "RGB LED" },
    ]);
    const pins = parsePinList("0:ps:BOOT,1:ap:,48:p:RGB LED");
    expect(parsePinList(formatPinList(pins))).toEqual(pins);
  });
});

describe("device identity", () => {
  const id = (friendlyName: string, chipId = "", transportName = "MockDevice", transportId?: string) =>
    ({ friendlyName, chipId, transportName, transportId, model: { name: "", version: "", fw: "" } });

  it("keys by chip id, else transport id, else a counter", () => {
    expect(deviceKey(id("Rex", "0011223344AA", "x", "ble-id"), "ble")).toBe("chip:0011223344AA");
    expect(deviceKey(id("", "", "x", "ble-id"), "ble")).toBe("ble-id");
    expect(deviceKey(id(""), "serial")).toMatch(/^serial#\d+$/);
  });

  it("labels with the friendly name, adding chip digits only on a clash", () => {
    const a = id("Rex", "0011223344AA"), b = id("Rex", "00112233BEEF"), c = id("Bolt", "001122330001");
    expect(displayLabel(a, [a, c])).toBe("Rex");
    expect(displayLabel(a, [a, b, c])).toBe("Rex ·44AA");
    expect(displayLabel(id("", "", "USB 303a:1001"))).toBe("USB 303a:1001");
  });
});
