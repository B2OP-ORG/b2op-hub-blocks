import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { useApp } from "../src/state/store";
import { autoConnect, connect, disconnect, disconnectAll } from "../src/run/connections";
import { wantedKeys } from "../src/run/autoConnect";
import { newMultiFileProject } from "../src/project/format";
import { HubProtocolV1 } from "../src/device/protocol";
import { keyOfChip } from "../src/project/hubBindings";

const CHIP = "0000000000AA";
const KEY = keyOfChip(CHIP);

beforeEach(async () => {
  await disconnectAll();
  localStorage.clear();
  const p = newMultiFileProject("Auto", "python");
  useApp.setState({
    mfp: p, console: [], knownDevices: [], lostDevices: [], heldDevices: [], fwPrompts: [],
    editorSettings: { ...useApp.getState().editorSettings, autoReconnect: true },
  });
});

afterEach(async () => {
  vi.restoreAllMocks();
  await disconnectAll();
});

describe("auto-reconnect", () => {
  it("a dropped hub is lost, and wanted until it's back", async () => {
    const key = await connect({ kind: "mock", mock: { chipId: CHIP } });
    expect(key).toBe(KEY);
    await useApp.getState().devices[KEY]!.handle.transport.disconnect(); // link drop
    expect(useApp.getState().devices[KEY]).toBeUndefined();
    expect(useApp.getState().lostDevices).toEqual([KEY]);
    expect(wantedKeys()).toEqual([KEY]);

    const r = await autoConnect({ kind: "mock", mock: { chipId: CHIP } }, (k) => wantedKeys().includes(k));
    expect(r).toEqual({ status: "connected", key: KEY });
    expect(useApp.getState().devices[KEY]).toBeTruthy();
    expect(useApp.getState().lostDevices).toEqual([]);
    expect(wantedKeys()).toEqual([]);
    expect(useApp.getState().console.some((e) => /reconnected/.test(e.text))).toBe(true);
  });

  it("a hub the user disconnected is held until connected by hand", async () => {
    await connect({ kind: "mock", mock: { chipId: CHIP } });
    useApp.getState().bindHub(CHIP, "main.py");
    await disconnect(KEY);
    expect(useApp.getState().heldDevices).toEqual([KEY]);
    expect(wantedKeys()).toEqual([]);
    await connect({ kind: "mock", mock: { chipId: CHIP } });
    expect(useApp.getState().heldDevices).toEqual([]);
  });

  it("project hubs are wanted while away; nothing when the setting is off", () => {
    useApp.getState().bindHub(CHIP, "main.py");
    expect(wantedKeys()).toEqual([KEY]);
    useApp.getState().updateEditorSettings({ autoReconnect: false });
    expect(wantedKeys()).toEqual([]);
  });

  it("an unwanted hub is closed again without stopping its program, silently", async () => {
    const stop = vi.spyOn(HubProtocolV1.prototype, "stop");
    const r = await autoConnect({ kind: "mock", mock: { chipId: "0000000000BB", stdout: "x" } }, () => false);
    expect(r).toEqual({ status: "unwanted", key: keyOfChip("0000000000BB") });
    expect(stop).not.toHaveBeenCalled();
    expect(useApp.getState().devices[keyOfChip("0000000000BB")]).toBeUndefined();
    expect(useApp.getState().connecting).toBe(0);
    expect(useApp.getState().console).toEqual([]);
  });

  it("an already connected hub is unwanted", async () => {
    await connect({ kind: "mock", mock: { chipId: CHIP } });
    const r = await autoConnect({ kind: "mock", mock: { chipId: CHIP } }, () => true);
    expect(r.status).toBe("unwanted");
    expect(useApp.getState().deviceOrder).toEqual([KEY]);
  });

  it("an old hub is refused without a dialog", async () => {
    const r = await autoConnect({ kind: "mock", mock: { chipId: CHIP, protoVer: 0x01030000 } }, () => true);
    expect(r.status).toBe("refused");
    expect(useApp.getState().devices[KEY]).toBeUndefined();
  });

  it("remembers the BLE id when the hub is later used over another link", () => {
    const base = { key: KEY, driverId: "b2op-hub", friendlyName: "Rex", chipId: CHIP, transportName: "x", lastSeen: "" };
    useApp.getState().rememberDevice({ ...base, kind: "ble", transportId: "ble-id" });
    useApp.getState().rememberDevice({ ...base, kind: "serial", transportId: "usb:1:2#1" });
    expect(useApp.getState().knownDevices[0]).toMatchObject({ kind: "serial", bleId: "ble-id" });
  });
});
