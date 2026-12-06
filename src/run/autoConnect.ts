// Auto-reconnect: hubs whose link dropped this session and the active
// project's bound hubs connect again on their own, as far as the browser
// allows that without a chooser:
//  - BLE: devices picked in the chooser since the page opened, plus
//    navigator.bluetooth.getDevices() where the browser has it (the hub's BLE
//    id is remembered per known device). watchAdvertisements() tells when a hub is
//    back; without it (or when it fails) the hub is probed with a GATT
//    connect now and then, backing off while it stays away. A probe is given
//    up when the user starts a connect: a pending connect to an absent hub
//    holds the adapter's connect slot.
//  - USB: ports from navigator.serial.getPorts(). A hub's identity is only
//    known after its HELLO, so each port that appears is opened once; hubs
//    that aren't wanted are closed again (their program keeps running) and
//    remembered, so they're reconnected only if they become wanted.
// Hubs the user disconnected stay away until connected by hand again.

import { create } from "zustand";
import { useApp, type KnownDevice } from "../state/store";
import { keyOfChip } from "../project/hubBindings";
import type { ConnectRequest } from "../device/drivers";
import { permittedBleDevices } from "../device/transport/ble";
import { autoConnect, type AutoConnectResult } from "./connections";

const TICK_MS = 5000;
/** A BLE probe (GATT connect + handshake) is given up after this long. */
const BLE_PROBE_TIMEOUT_MS = 8000;
/** BLE probe backoff per hub while it stays away: doubles from MIN to MAX. */
const BLE_BACKOFF_MIN_MS = 5000;
const BLE_BACKOFF_MAX_MS = 60_000;
/** Hubs watched by advertisements are still probed this rarely (adverts can go missing). */
const BLE_WATCHED_PROBE_MS = 60_000;
/** A port that failed (hub still booting, busy elsewhere, not a hub) is retried after this, at most SERIAL_MAX_TRIES times. */
const SERIAL_RETRY_MS = 3000;
const SERIAL_MAX_TRIES = 3;
/** Delay before looking at a port that was just plugged in (the hub boots). */
const SERIAL_PLUG_DELAY_MS = 1500;

/** Device keys auto-reconnect is waiting for (Devices tab: "reconnects when found"). */
export const useAutoConnect = create<{ watched: string[] }>(() => ({ watched: [] }));

/** Keys that refused the handshake this session (old firmware): not tried again. */
const refused = new Set<string>();

/** Hubs to bring back: lost + the project's, minus connected / held / refused ones. */
export function wantedKeys(): string[] {
  const s = useApp.getState();
  if (!s.editorSettings.autoReconnect) return [];
  const keys = new Set([...s.lostDevices, ...s.mfp.hubs.map((h) => keyOfChip(h.chipId))]);
  return [...keys].filter((k) => !s.devices[k] && !s.heldDevices.includes(k) && !refused.has(k));
}

// ── Attempts (one at a time) ─────────────────────────────────────────────────

let busy = false;
let current: AbortController | null = null;

async function attempt(req: Pick<ConnectRequest, "kind" | "bleDevice" | "serialPort">, timeoutMs?: number): Promise<AutoConnectResult | null> {
  if (busy || useApp.getState().connecting > 0) return null;
  busy = true;
  const ac = new AbortController();
  current = ac;
  const timer = timeoutMs ? setTimeout(() => ac.abort(), timeoutMs) : undefined;
  try {
    return await autoConnect({ ...req, signal: ac.signal }, (k) => wantedKeys().includes(k));
  } finally {
    clearTimeout(timer);
    current = null;
    busy = false;
  }
}

// ── BLE ──────────────────────────────────────────────────────────────────────

interface BleTarget { key: string; device: BluetoothDevice }

/** Running advertisement watches by device id. */
const watches = new Map<string, { key: string; stop: () => void }>();
/** Device ids whose advertisements can't be watched (no API / it failed). */
const noAdverts = new Set<string>();
/** Per key: next probe time and current backoff. */
const bleNext = new Map<string, { at: number; backoff: number }>();
let probeRound = 0;

const bleIdOf = (k: KnownDevice | undefined) => k?.bleId ?? (k?.kind === "ble" ? k.transportId : undefined);

async function bleTargets(wanted: string[]): Promise<BleTarget[]> {
  if (!wanted.length) return [];
  const known = useApp.getState().knownDevices;
  const ids = new Map<string, string>();
  for (const key of wanted) {
    const id = bleIdOf(known.find((k) => k.key === key));
    if (id) ids.set(id, key);
  }
  if (!ids.size) return [];
  const devices = await permittedBleDevices();
  return devices.flatMap((device) => (ids.has(device.id) ? [{ key: ids.get(device.id)!, device }] : []));
}

function watch(t: BleTarget): void {
  const id = t.device.id;
  if (watches.has(id) || noAdverts.has(id)) return;
  if (typeof t.device.watchAdvertisements !== "function") { noAdverts.add(id); return; }
  const ac = new AbortController();
  const onAdvert = () => { void tryBle(t, true); };
  const stop = () => { ac.abort(); t.device.removeEventListener("advertisementreceived", onAdvert); watches.delete(id); };
  t.device.addEventListener("advertisementreceived", onAdvert);
  watches.set(id, { key: t.key, stop });
  t.device.watchAdvertisements({ signal: ac.signal }).catch(() => {
    if (ac.signal.aborted) return;
    stop();
    noAdverts.add(id);
  });
}

/** Per key: when an advertising hub that failed to connect may be tried again. */
const advertRetry = new Map<string, number>();

/** Connect a BLE target if it's due (`advert`: it's advertising right now). */
async function tryBle(t: BleTarget, advert: boolean): Promise<void> {
  if (!wantedKeys().includes(t.key)) return;
  const now = Date.now();
  const next = bleNext.get(t.key);
  if (advert ? (advertRetry.get(t.key) ?? 0) > now : (next?.at ?? 0) > now) return;
  const r = await attempt({ kind: "ble", bleDevice: t.device }, BLE_PROBE_TIMEOUT_MS);
  if (!r) return;
  if (r.status === "connected") { bleNext.delete(t.key); advertRetry.delete(t.key); return; }
  if (r.status === "refused") refused.add(t.key);
  if (advert) { advertRetry.set(t.key, Date.now() + BLE_BACKOFF_MIN_MS); return; }
  const backoff = watches.has(t.device.id)
    ? BLE_WATCHED_PROBE_MS
    : Math.min(next ? next.backoff * 2 : BLE_BACKOFF_MIN_MS, BLE_BACKOFF_MAX_MS);
  bleNext.set(t.key, { at: Date.now() + backoff, backoff });
}

async function bleStep(targets: BleTarget[]): Promise<void> {
  const ids = new Set(targets.map((t) => t.device.id));
  for (const [id, w] of [...watches]) if (!ids.has(id)) w.stop();
  for (const t of targets) watch(t);
  // Probe one due hub per tick, round robin. Hubs whose advertisements are
  // watched only as a safety net, BLE_WATCHED_PROBE_MS after being watched.
  const now = Date.now();
  for (const t of targets) {
    if (watches.has(t.device.id) && !bleNext.has(t.key)) bleNext.set(t.key, { at: now + BLE_WATCHED_PROBE_MS, backoff: BLE_WATCHED_PROBE_MS });
  }
  const due = targets.filter((t) => (bleNext.get(t.key)?.at ?? 0) <= now);
  if (due.length) await tryBle(due[probeRound++ % due.length], false);
}

// ── USB ──────────────────────────────────────────────────────────────────────

/** What a port turned out to be: the hub key behind it, or failed tries. */
const ports = new WeakMap<SerialPort, { key?: string; tries: number; at: number }>();

const serialSupported = () => typeof navigator !== "undefined" && !!navigator.serial?.getPorts;

async function serialStep(): Promise<void> {
  if (!serialSupported()) return;
  let list: SerialPort[];
  try { list = await navigator.serial.getPorts(); } catch { return; }
  for (const port of list) {
    if (port.readable) continue; // open: a session of ours (or being opened)
    const st = ports.get(port) ?? { tries: 0, at: 0 };
    if (st.key) {
      if (!wantedKeys().includes(st.key)) continue;
    } else if (st.tries >= SERIAL_MAX_TRIES || st.at > Date.now()) {
      continue;
    }
    const r = await attempt({ kind: "serial", serialPort: port });
    if (!r) return; // another attempt / a manual connect is running
    if (r.status === "connected" || r.status === "unwanted") {
      ports.set(port, { key: r.key, tries: 0, at: 0 });
    } else {
      ports.set(port, { tries: r.status === "refused" ? SERIAL_MAX_TRIES : st.tries + 1, at: Date.now() + SERIAL_RETRY_MS });
    }
    if (!wantedKeys().length) return;
  }
}

// ── Loop ─────────────────────────────────────────────────────────────────────

let ticking = false;
let soon: ReturnType<typeof setTimeout> | null = null;

async function tick(): Promise<void> {
  if (ticking) return;
  ticking = true;
  try {
    const wanted = wantedKeys();
    const targets = await bleTargets(wanted);
    const known = useApp.getState().knownDevices;
    const bleKeys = new Set(targets.map((t) => t.key));
    const watched = wanted.filter((k) => bleKeys.has(k)
      || (serialSupported() && (known.find((x) => x.key === k)?.kind ?? "serial") === "serial"));
    if (watched.join() !== useAutoConnect.getState().watched.join()) useAutoConnect.setState({ watched });
    if (!wanted.length) {
      for (const w of [...watches.values()]) w.stop();
      return;
    }
    await serialStep();
    await bleStep(targets);
  } finally {
    ticking = false;
  }
}

/** Run a tick shortly (state changed). */
function schedule(delayMs = 300): void {
  if (soon !== null) clearTimeout(soon);
  soon = setTimeout(() => { soon = null; void tick(); }, delayMs);
}

let started = false;

export function startAutoConnect(): void {
  if (started) return;
  started = true;
  setInterval(() => void tick(), TICK_MS);
  schedule(1000);
  useApp.subscribe((s, prev) => {
    // The user starts a connect: give up a background probe holding the adapter.
    if (s.connecting > prev.connecting) current?.abort();
    if (s.lostDevices !== prev.lostDevices) {
      // Just lost: look for it right away, no backoff left over.
      for (const k of s.lostDevices) {
        if (!prev.lostDevices.includes(k)) { bleNext.delete(k); advertRetry.delete(k); }
      }
    }
    if (s.lostDevices !== prev.lostDevices || s.heldDevices !== prev.heldDevices || s.devices !== prev.devices
      || s.mfp.hubs !== prev.mfp.hubs || s.knownDevices !== prev.knownDevices
      || s.editorSettings.autoReconnect !== prev.editorSettings.autoReconnect) {
      schedule();
    }
  });
  if (serialSupported()) {
    navigator.serial.addEventListener("connect", (e) => {
      ports.delete(e.target as SerialPort);
      schedule(SERIAL_PLUG_DELAY_MS);
    });
    navigator.serial.addEventListener("disconnect", (e) => { ports.delete(e.target as SerialPort); });
  }
}
