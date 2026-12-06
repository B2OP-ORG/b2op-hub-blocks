import { afterEach, describe, expect, it, vi } from "vitest";

afterEach(() => {
  vi.unstubAllGlobals();
  vi.resetModules();
});

describe("BLE session devices", () => {
  it("a device picked this session stays connectable without getDevices()", async () => {
    // Web Bluetooth without the new permissions backend: no getDevices().
    vi.stubGlobal("navigator", { ...navigator, bluetooth: { requestDevice: vi.fn() } });
    const { BleTransport, permittedBleDevices } = await import("../src/device/transport/ble");
    const device = {
      id: "dev-1", name: "Rex",
      gatt: { connected: false, connect: vi.fn().mockRejectedValue(new Error("out of range")), disconnect: vi.fn() },
      addEventListener: vi.fn(), removeEventListener: vi.fn(),
    } as unknown as BluetoothDevice;
    expect(await permittedBleDevices()).toEqual([]);
    await expect(new BleTransport({ device }).connect()).rejects.toThrow("out of range");
    expect(await permittedBleDevices()).toEqual([device]);
  });

  it("merges getDevices() where the browser has it", async () => {
    const other = { id: "dev-2" } as BluetoothDevice;
    vi.stubGlobal("navigator", { ...navigator, bluetooth: { getDevices: vi.fn().mockResolvedValue([other]) } });
    const { permittedBleDevices } = await import("../src/device/transport/ble");
    expect(await permittedBleDevices()).toEqual([other]);
  });
});
