// Driver registry: builds the connect choices from the registered drivers,
// opens one chooser per link kind with every driver's filters merged, then
// hands the picked device to the first driver that claims it.

import { BleTransport, NUS_SERVICE } from "../transport/ble";
import { SerialTransport } from "../transport/serial";
import { MockTransport, type MockOptions } from "../sim/mockHub";
import type { Transport, TransportKind } from "../transport/types";
import type { DeviceDriver, DeviceHandle, DriverOpenOptions } from "./types";
import { t } from "../../i18n";

const drivers: DeviceDriver[] = [];

export function registerDriver(d: DeviceDriver): void {
  if (drivers.some((x) => x.id === d.id)) return;
  drivers.push(d);
}

export function listDrivers(): readonly DeviceDriver[] {
  return drivers;
}

export function getDriver(id: string): DeviceDriver | undefined {
  return drivers.find((d) => d.id === id);
}

export function driversFor(kind: TransportKind): DeviceDriver[] {
  return drivers.filter((d) => d.transports.includes(kind));
}

/** Merged Web Bluetooth chooser options of every BLE driver. */
export function bleChooserOptions(name?: string): { filters: BluetoothLEScanFilter[]; optionalServices: BluetoothServiceUUID[] } {
  const ble = driversFor("ble");
  const filters = ble.flatMap((d) => d.bleFilters?.({ name }) ?? []);
  const optionalServices = [...new Set(ble.flatMap((d) => [...(d.bleOptionalServices ?? [])]))]
    .filter((s) => s !== NUS_SERVICE); // BleTransport always adds NUS
  return { filters, optionalServices };
}

/** Merged Web Serial filters; undefined (any port) when some driver accepts any port. */
export function serialChooserFilters(): SerialPortFilter[] | undefined {
  const serial = driversFor("serial");
  if (serial.length === 0 || serial.some((d) => !d.serialFilters?.length)) return undefined;
  return serial.flatMap((d) => [...(d.serialFilters ?? [])]);
}

export interface ConnectRequest {
  kind: TransportKind;
  /** BLE: list only devices with this name / name prefix. */
  name?: string;
  /** Reuse an already permitted BLE device / serial port (reconnect without a chooser). */
  bleDevice?: BluetoothDevice;
  serialPort?: SerialPort;
  /** BLE: gives up a pending GATT connect (background reconnect probes). */
  signal?: AbortSignal;
  /** Simulated device options. */
  mock?: MockOptions;
}

/** The transport for a request (chooser not opened yet; it opens in transport.connect()). */
export function createTransport(req: ConnectRequest): Transport {
  switch (req.kind) {
    case "ble": {
      const { filters, optionalServices } = bleChooserOptions(req.name);
      return new BleTransport({ filters, optionalServices, device: req.bleDevice, signal: req.signal });
    }
    case "serial":
      return new SerialTransport({ filters: serialChooserFilters(), port: req.serialPort });
    case "mock":
      return new MockTransport(req.mock);
  }
}

/** Driver for the connected device: specific drivers first, then catch-all ones, each in registration order. */
export function pickDriver(transport: Transport): DeviceDriver | undefined {
  const ds = driversFor(transport.kind);
  return [...ds.filter((d) => !d.catchAll), ...ds.filter((d) => d.catchAll)].find((d) => d.matches(transport));
}

/**
 * Open the chooser (or reuse the given device), connect, pick a driver and
 * run its handshake. The transport is closed again when anything fails.
 */
export async function connectDevice(req: ConnectRequest, opts: DriverOpenOptions = {}): Promise<DeviceHandle> {
  if (driversFor(req.kind).length === 0) throw new Error(t("deviceErrors.noDriver", { kind: req.kind }));
  const transport = createTransport(req);
  await transport.connect();
  try {
    const driver = pickDriver(transport);
    if (!driver) throw new Error(t("deviceErrors.unsupported", { name: transport.info.name }));
    return await driver.open(transport, opts);
  } catch (e) {
    try { await transport.disconnect(); } catch { /* noop */ }
    throw e;
  }
}
