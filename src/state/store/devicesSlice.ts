import type { StateCreator } from "zustand";
import type { DeviceHandle, LivePatch } from "../../device/drivers/types";
import type { TransportKind } from "../../device/transport/types";
import type { AppState, ConsoleEntry, TransferState } from "./types";

const MAX_CONSOLE = 500;
const KNOWN_KEY = "b2op.knownDevices";

/** Live readings of one device (filled by its live facet while inspected). */
export interface LiveState {
  batteryMv: number;
  batteryPct: number;
  buttons: Record<string, boolean>;
  orientation: { pitch: number; yaw: number; roll: number };
  sensorValues: Record<string, number[]>;
  /** Port name → mode `sensorValues` came from. */
  sensorModes: Record<string, number>;
  /** Port name → attached device type. */
  portTypes: Record<string, number>;
}

export const EMPTY_LIVE: LiveState = {
  batteryMv: 0,
  batteryPct: 0,
  buttons: {},
  orientation: { pitch: 0, yaw: 0, roll: 0 },
  sensorValues: {},
  sensorModes: {},
  portTypes: {},
};

/** One connected device. */
export interface DeviceSession {
  /** Stable device key (chip id, else transport id). */
  key: string;
  handle: DeviceHandle;
  kind: TransportKind;
  /** Mirrors handle.identity.friendlyName (reactive copy; rename updates it). */
  friendlyName: string;
  running: boolean;
  /** A stop / disconnect / rename is in flight. */
  busy: boolean;
  live: LiveState;
  /** Newer firmware available (null: up to date / unknown). */
  latestFw: string | null;
  transfer: TransferState | null;
  /** Cancel clicked; stays true ("Cancelling…") until the transfer ends. */
  transferCancel: boolean;
  transferController: AbortController | null;
}

/** A device seen before (persisted): listed for reconnecting. */
export interface KnownDevice {
  key: string;
  driverId: string;
  kind: TransportKind;
  friendlyName: string;
  chipId: string;
  transportName: string;
  transportId?: string;
  /** BLE device id (BluetoothDevice.id), kept when the hub was last connected over another link. */
  bleId?: string;
  /** ISO time of the last connect. */
  lastSeen: string;
}

function loadKnown(): KnownDevice[] {
  try {
    const raw = localStorage.getItem(KNOWN_KEY);
    const list = raw ? JSON.parse(raw) as KnownDevice[] : [];
    return Array.isArray(list) ? list.filter((d) => d && typeof d.key === "string") : [];
  } catch {
    return [];
  }
}

function saveKnown(list: KnownDevice[]): void {
  try { localStorage.setItem(KNOWN_KEY, JSON.stringify(list)); } catch { /* quota */ }
}

export interface DevicesSlice {
  devices: Record<string, DeviceSession>;
  /** Connect order (Devices tab order). */
  deviceOrder: string[];
  /** Default target of Run / Upload / REPL and the Inspector (unless pinned). */
  activeDeviceKey: string | null;
  /** Connect attempts in flight. */
  connecting: number;
  /** Last connect error (cleared by the next attempt). */
  connectionError: string | null;
  console: ConsoleEntry[];
  knownDevices: KnownDevice[];
  /** Connected devices waiting to show their firmware-update prompt (connect order). */
  fwPrompts: string[];
  /** Devices whose link dropped this session (auto-reconnect candidates; session only). */
  lostDevices: string[];
  /** Devices the user disconnected this session: never auto-connected until connected by hand. */
  heldDevices: string[];

  addSession: (s: DeviceSession) => void;
  patchSession: (key: string, patch: Partial<Omit<DeviceSession, "key">>) => void;
  patchLive: (key: string, patch: LivePatch) => void;
  removeSession: (key: string) => void;
  setActiveDevice: (key: string | null) => void;
  setRunning: (key: string, running: boolean) => void;
  setConnecting: (delta: 1 | -1, error?: string | null) => void;

  appendConsole: (kind: ConsoleEntry["kind"], text: string, deviceKey?: string) => void;
  clearConsole: () => void;

  /** Transfer progress of a device; null ends it (and resets cancel state). */
  setTransfer: (key: string, t: TransferState | null) => void;
  /** Abort signal of a device's current transfer (created on first use). */
  transferSignal: (key: string) => AbortSignal;
  cancelTransfer: (key: string) => void;

  rememberDevice: (d: KnownDevice) => void;
  forgetDevice: (key: string) => void;
  /** Mark / unmark a device as lost (link dropped) or held (disconnected by the user). */
  setLost: (key: string, lost: boolean) => void;
  setHeld: (key: string, held: boolean) => void;

  /** Offer a firmware update for a device (once per connect). */
  queueFwPrompt: (key: string) => void;
  /** Its prompt was answered; null drops every queued prompt ("don't show again"). */
  dismissFwPrompt: (key: string | null) => void;
}

/** `list` with `key` added / removed; no change (same array) when already so. */
function toggled<F extends string>(field: F, list: string[], key: string, on: boolean): Partial<Record<F, string[]>> {
  if (list.includes(key) === on) return {};
  return { [field]: on ? [...list, key] : list.filter((k) => k !== key) } as Partial<Record<F, string[]>>;
}

export const createDevicesSlice: StateCreator<AppState, [], [], DevicesSlice> = (set, get) => {
  const patch = (key: string, fn: (d: DeviceSession) => Partial<DeviceSession> | null) => set((s) => {
    const d = s.devices[key];
    if (!d) return {};
    const p = fn(d);
    return p ? { devices: { ...s.devices, [key]: { ...d, ...p } } } : {};
  });

  return {
    devices: {},
    deviceOrder: [],
    activeDeviceKey: null,
    connecting: 0,
    connectionError: null,
    console: [],
    knownDevices: loadKnown(),
    fwPrompts: [],
    lostDevices: [],
    heldDevices: [],

    addSession: (d) => set((s) => ({
      devices: { ...s.devices, [d.key]: d },
      deviceOrder: s.deviceOrder.includes(d.key) ? s.deviceOrder : [...s.deviceOrder, d.key],
      activeDeviceKey: s.activeDeviceKey && s.devices[s.activeDeviceKey] ? s.activeDeviceKey : d.key,
    })),

    patchSession: (key, p) => patch(key, () => p),

    patchLive: (key, lp) => patch(key, (d) => {
      const live = { ...d.live };
      if (lp.battery) { live.batteryMv = lp.battery.mv; live.batteryPct = lp.battery.pct; }
      if (lp.buttons) live.buttons = lp.buttons;
      if (lp.orientation) live.orientation = lp.orientation;
      if (lp.portTypes) {
        // Another device on a port: its old values are meaningless.
        const changed = Object.keys(lp.portTypes).filter((n) => live.portTypes[n] !== lp.portTypes![n]);
        if (changed.length) {
          live.sensorValues = { ...live.sensorValues };
          live.sensorModes = { ...live.sensorModes };
          for (const n of changed) { delete live.sensorValues[n]; delete live.sensorModes[n]; }
        }
        live.portTypes = { ...live.portTypes, ...lp.portTypes };
      }
      if (lp.sensorValues) live.sensorValues = { ...live.sensorValues, ...lp.sensorValues };
      if (lp.sensorModes) live.sensorModes = { ...live.sensorModes, ...lp.sensorModes };
      return { live };
    }),

    removeSession: (key) => set((s) => {
      if (!s.devices[key]) return {};
      const devices = { ...s.devices };
      delete devices[key];
      const deviceOrder = s.deviceOrder.filter((k) => k !== key);
      const activeDeviceKey = s.activeDeviceKey === key ? (deviceOrder[0] ?? null) : s.activeDeviceKey;
      return { devices, deviceOrder, activeDeviceKey, fwPrompts: s.fwPrompts.filter((k) => k !== key) };
    }),

    setActiveDevice: (activeDeviceKey) => set((s) => (activeDeviceKey === null || s.devices[activeDeviceKey] ? { activeDeviceKey } : {})),

    setRunning: (key, running) => patch(key, (d) => (d.running === running ? null : { running })),

    setConnecting: (delta, error) => set((s) => ({
      connecting: Math.max(0, s.connecting + delta),
      ...(error !== undefined ? { connectionError: error } : {}),
    })),

    appendConsole: (kind, text, deviceKey) => set((s) => {
      const next = s.console.length >= MAX_CONSOLE ? s.console.slice(s.console.length - MAX_CONSOLE + 1) : s.console.slice();
      next.push({ ts: Date.now(), kind, text, ...(deviceKey ? { deviceKey } : {}) });
      return { console: next };
    }),

    clearConsole: () => set({ console: [] }),

    setTransfer: (key, transfer) => patch(key, () => (transfer
      ? { transfer }
      : { transfer: null, transferCancel: false, transferController: null })),

    transferSignal: (key) => {
      const d = get().devices[key];
      if (!d) return AbortSignal.abort();
      if (d.transferController) return d.transferController.signal;
      const c = new AbortController();
      patch(key, () => ({ transferController: c }));
      return c.signal;
    },

    cancelTransfer: (key) => {
      const d = get().devices[key];
      if (!d) return;
      patch(key, () => ({ transferCancel: true }));
      d.transferController?.abort();
    },

    rememberDevice: (d) => set((s) => {
      const prev = s.knownDevices.find((k) => k.key === d.key);
      const bleId = d.kind === "ble" ? d.transportId : d.bleId ?? prev?.bleId;
      const entry = bleId ? { ...d, bleId } : d;
      const knownDevices = [entry, ...s.knownDevices.filter((k) => k.key !== d.key)];
      saveKnown(knownDevices);
      return { knownDevices };
    }),

    forgetDevice: (key) => set((s) => {
      const knownDevices = s.knownDevices.filter((k) => k.key !== key);
      saveKnown(knownDevices);
      return { knownDevices, lostDevices: s.lostDevices.filter((k) => k !== key) };
    }),

    setLost: (key, lost) => set((s) => toggled("lostDevices", s.lostDevices, key, lost)),
    setHeld: (key, held) => set((s) => toggled("heldDevices", s.heldDevices, key, held)),

    queueFwPrompt: (key) => set((s) => (s.devices[key] && !s.fwPrompts.includes(key) ? { fwPrompts: [...s.fwPrompts, key] } : {})),
    dismissFwPrompt: (key) => set((s) => ({ fwPrompts: key === null ? [] : s.fwPrompts.filter((k) => k !== key) })),
  };
};
