import type { DataListener, Transport, TransportInfo, Unsubscribe } from "./types";
import { TransportError } from "./types";
import { t } from "../../i18n";

export const NUS_SERVICE = "6e400001-b5a3-f393-e0a9-e50e24dcca9e";
export const NUS_RX = "6e400002-b5a3-f393-e0a9-e50e24dcca9e"; // host -> device (write)
export const NUS_TX = "6e400003-b5a3-f393-e0a9-e50e24dcca9e"; // device -> host (notify)

// Safe chunk = ATT MTU (23) - 3 opcode/handle bytes. Upgraded via
// setChunkSize() after the app-level MTU handshake in HubProtocol.
const DEFAULT_CHUNK = 20;
const MIN_CHUNK = 20;
const MAX_CHUNK = 512;

/** Manufacturer data the B2OP hub advertises (1.3+): company 0xFFFF, then "B2", then 3 MAC bytes. */
export const B2OP_MFR_COMPANY = 0xFFFF;
export const B2OP_MFR_PREFIX = Uint8Array.of(0x42, 0x32); // "B2"

/**
 * Chooser filters for B2OP hubs. Hubs ≥ 1.3 are matched by manufacturer data
 * (their name is user-set); the name prefixes keep older firmware visible.
 * With `name`, only hubs called exactly that or starting with it are listed
 * ("connect to a specific hub").
 */
export function b2opBleFilters(name?: string): BluetoothLEScanFilter[] {
  const n = name?.trim();
  if (n) return [{ name: n }, { namePrefix: n }];
  return [
    { manufacturerData: [{ companyIdentifier: B2OP_MFR_COMPANY, dataPrefix: B2OP_MFR_PREFIX }] },
    { namePrefix: "B2OP" },
    { namePrefix: "Hub" },
  ];
}

export interface BleConnectOptions {
  /** Chooser filters (default: b2opBleFilters()). */
  filters?: BluetoothLEScanFilter[];
  /** GATT services to unlock besides the NUS service. */
  optionalServices?: BluetoothServiceUUID[];
  /** Reconnect to an already permitted device (navigator.bluetooth.getDevices()) instead of opening the chooser. */
  device?: BluetoothDevice;
  /**
   * Gives up the GATT connect (rejects with AbortError). Background reconnect
   * probes use it: a pending connect to an absent hub holds the adapter's
   * connect slot and would stall a connect the user started.
   */
  signal?: AbortSignal;
}

export function bleSupported(): boolean {
  return typeof navigator !== "undefined" && "bluetooth" in navigator;
}

// Session-scoped (in-memory, resets on reload) reason why BLE can't be used.
// Checked once on load for the Web Bluetooth API; set later if connecting
// fails because no Bluetooth adapter is present.
let bleUnavailableReason: string | null = bleSupported() ? null : t("deviceErrors.noWebBluetooth");

/** Null when BLE may be used, otherwise a human-readable reason. */
export function bleUnavailable(): string | null {
  return bleUnavailableReason;
}

// Every device picked in the chooser this page session, by id. A
// BluetoothDevice object stays usable until reload: gatt.connect() on it needs
// no chooser, even without getDevices() (Chrome flag
// #enable-web-bluetooth-new-permissions-backend), so hubs that drop can be
// reconnected without one.
const sessionDevices = new Map<string, BluetoothDevice>();

/**
 * BLE devices this page may connect without a chooser: the ones picked this
 * session plus, where the browser has it, getDevices() (permissions kept
 * across reloads). Picked objects come first (same id: the one in use).
 */
export async function permittedBleDevices(): Promise<BluetoothDevice[]> {
  const out = new Map(sessionDevices);
  if (typeof navigator !== "undefined" && navigator.bluetooth?.getDevices) {
    try {
      for (const d of await navigator.bluetooth.getDevices()) if (!out.has(d.id)) out.set(d.id, d);
    } catch { /* not permitted / unsupported */ }
  }
  return [...out.values()];
}

function isNoAdapterError(e: unknown): boolean {
  const err = e as { name?: string; message?: string } | null;
  return !!err && (err.name === "NotFoundError" || err.name === "NotSupportedError")
    && /adapter/i.test(err.message ?? "");
}

export class BleTransport implements Transport {
  readonly kind = "ble" as const;
  info: TransportInfo = { name: "" };
  private device: BluetoothDevice | null = null;
  private rxChar: BluetoothRemoteGATTCharacteristic | null = null;
  private txChar: BluetoothRemoteGATTCharacteristic | null = null;
  private dataCbs = new Set<DataListener>();
  private discCbs = new Set<() => void>();
  private writeQueue: Promise<void> = Promise.resolve();
  private writeAbortSignal: { aborted: boolean } | null = null;
  private writeCount = 0;
  private chunkSize = DEFAULT_CHUNK;
  private readonly opts: BleConnectOptions;

  constructor(opts: BleConnectOptions = {}) {
    this.opts = opts;
  }

  /** The chosen device (null before connect / after disconnect). */
  get bleDevice(): BluetoothDevice | null { return this.device; }

  setChunkSize(bytes: number): void {
    if (!Number.isFinite(bytes)) return;
    this.chunkSize = Math.max(MIN_CHUNK, Math.min(bytes | 0, MAX_CHUNK));
    this.info = { ...this.info, mtu: this.chunkSize + 3 };
  }

  get connected(): boolean {
    return this.device?.gatt?.connected === true;
  }

  async connect(): Promise<void> {
    if (bleUnavailableReason) {
      throw new TransportError(bleUnavailableReason);
    }
    // Linux BlueZ often drops the NUS service UUID from surfaced advertisement
    // data, so a services-only filter hides the device. Filter on manufacturer
    // data / names and let optionalServices unlock the GATT service on connect.
    let device: BluetoothDevice;
    try {
      device = this.opts.device ?? await navigator.bluetooth.requestDevice({
        filters: this.opts.filters ?? b2opBleFilters(),
        optionalServices: [NUS_SERVICE, ...(this.opts.optionalServices ?? [])],
      });
    } catch (e) {
      if (isNoAdapterError(e)) {
        bleUnavailableReason = t("deviceErrors.noAdapter");
        throw new TransportError(bleUnavailableReason);
      }
      throw e;
    }
    this.device = device;
    sessionDevices.set(device.id, device);
    this.info = { name: device.name ?? "BLE device", id: device.id };

    // gatt.disconnect() makes a pending gatt.connect() reject (AbortError).
    // Only listened to during setup: an established link ignores the signal.
    const signal = this.opts.signal;
    const onAbort = () => device.gatt?.disconnect();
    signal?.addEventListener("abort", onAbort);
    try {
      await this.setupGatt(device, signal);
    } finally {
      signal?.removeEventListener("abort", onAbort);
    }
  }

  /**
   * Retry GATT setup once. BlueZ caches stale GATT handles after a peripheral
   * power cycle; the first attempt clears the cache, the second succeeds.
   * The disconnect listener is intentionally added only after successful setup
   * so a gatt.disconnect() during the retry doesn't fire UI callbacks.
   */
  private async setupGatt(device: BluetoothDevice, signal: AbortSignal | undefined): Promise<void> {
    let lastError: unknown;
    for (let attempt = 0; attempt < 2; attempt++) {
      if (signal?.aborted) throw new DOMException("Connect aborted", "AbortError");
      try {
        const server = await device.gatt!.connect();
        const service = await server.getPrimaryService(NUS_SERVICE);
        this.rxChar = await service.getCharacteristic(NUS_RX);
        this.txChar = await service.getCharacteristic(NUS_TX);
        this.txChar.addEventListener("characteristicvaluechanged", this.handleNotify);
        // Chrome keeps a per-page notify session per characteristic id; BlueZ
        // ids are object paths, identical when the same hub comes back after a
        // link loss. That stale session can't be stopped while disconnected, and
        // startNotifications() then reports success without binding this new
        // characteristic object: no notification would ever reach the page
        // (until reload). Stopping first drops the stale session; a no-op when
        // there is none.
        try { await this.txChar.stopNotifications(); } catch { /* none active */ }
        await this.txChar.startNotifications();
        device.addEventListener("gattserverdisconnected", this.handleDisconnect);
        return;
      } catch (e) {
        lastError = e;
        if (this.txChar) {
          this.txChar.removeEventListener("characteristicvaluechanged", this.handleNotify);
          this.txChar = null;
        }
        this.rxChar = null;
        if (device.gatt?.connected) device.gatt.disconnect();
        if (attempt === 0) await new Promise((r) => setTimeout(r, 500));
      }
    }
    throw lastError;
  }

  async disconnect(): Promise<void> {
    if (this.device?.gatt?.connected) {
      this.device.gatt.disconnect();
    }
    this.cleanup();
  }

  abort(): void {
    if (this.writeAbortSignal) this.writeAbortSignal.aborted = true;
  }

  write(chunk: Uint8Array): Promise<void> {
    return this.doWrite(chunk, /*fast=*/ false);
  }

  writeFast(chunk: Uint8Array): Promise<void> {
    return this.doWrite(chunk, /*fast=*/ true);
  }

  private doWrite(chunk: Uint8Array, fast: boolean): Promise<void> {
    if (!this.rxChar) throw new TransportError("Not connected");
    const rx = this.rxChar;
    // Each call gets a fresh abort signal; abort() sets the current one.
    const abortSignal: { aborted: boolean } = { aborted: false };
    this.writeAbortSignal = abortSignal;
    let result: Promise<void> = this.writeQueue;
    for (let offset = 0; offset < chunk.length; offset += this.chunkSize) {
      const slice = chunk.subarray(offset, offset + this.chunkSize);
      const step = result.then(async () => {
        if (abortSignal.aborted) throw new Error("aborted");
        this.writeCount++;
        const buf = new Uint8Array(slice.byteLength);
        buf.set(slice);
        try {
          if (fast) {
            await rx.writeValueWithoutResponse(buf);
          } else {
            await rx.writeValueWithResponse(buf);
          }
        } catch (e) {
          console.error("[ble] write failed at offset", offset, "len", slice.byteLength, "fast=", fast, e);
          throw e;
        }
      });
      // writeQueue advances even on error so future writes aren't silently dropped.
      this.writeQueue = step.catch(() => {});
      result = step;
    }
    return result;
  }

  onData(cb: DataListener): Unsubscribe {
    this.dataCbs.add(cb);
    return () => this.dataCbs.delete(cb);
  }

  onDisconnect(cb: () => void): Unsubscribe {
    this.discCbs.add(cb);
    return () => this.discCbs.delete(cb);
  }

  private handleNotify = (ev: Event) => {
    const target = ev.target as BluetoothRemoteGATTCharacteristic;
    const value = target.value;
    if (!value) return;
    const bytes = new Uint8Array(value.buffer, value.byteOffset, value.byteLength);
    this.emit(bytes);
  };

  private emit(bytes: Uint8Array) {
    for (const cb of this.dataCbs) cb(bytes);
  }

  private handleDisconnect = () => {
    for (const cb of this.discCbs) cb();
  };

  private cleanup() {
    if (this.device) {
      this.device.removeEventListener("gattserverdisconnected", this.handleDisconnect);
    }
    if (this.txChar) {
      this.txChar.removeEventListener("characteristicvaluechanged", this.handleNotify);
    }
    this.device = null;
    this.rxChar = null;
    this.txChar = null;
    this.chunkSize = DEFAULT_CHUNK;
  }
}
