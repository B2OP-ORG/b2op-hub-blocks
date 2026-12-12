// Connect / disconnect / rename devices and wire their events into the store.
// One DeviceSession per connected device, keyed by its device key.

import { connectDevice, deviceKey, type ConnectRequest, type DeviceHandle, type DeviceListeners } from "../device/drivers";
import { permittedBleDevices } from "../device/transport/ble";
import { HandshakeError, formatEchoFrame, formatNetValue, type NetEvent } from "../device/protocol";
import { showAlert, showChoice } from "../ui/dialog/api";
import { firmwareFor, loadFirmwareCatalog } from "../device/firmwareCatalog";
import { EMPTY_LIVE, deviceLabel, useApp, type KnownDevice } from "../state/store";
import { applyRemoteEvent, remoteDeviceGone } from "../remote/session";
import { fwPromptsEnabled } from "../ui/settings/constants";
import { killLiveRun, liveNetEvent, liveProgramEvent } from "./live/liveRun";
import { t } from "../i18n";

const log = (kind: "info" | "err", text: string, key?: string) => useApp.getState().appendConsole(kind, text, key);

/** Console line for a hub.net message the program sent / received. */
function formatNetEvent(ev: NetEvent): string {
  const value = ev.value === null ? "" : ` = ${formatNetValue(ev.value)}`;
  if (ev.received) return t("runs.log.netReceived", { name: ev.name, value, peer: ev.peer });
  return ev.peer ? t("runs.log.netSentTo", { name: ev.name, value, peer: ev.peer }) : t("runs.log.netSent", { name: ev.name, value });
}

/**
 * Listeners for a device being connected. Events can arrive during the
 * handshake, before its key is known (`ctx.key` null): the running state is
 * kept for addSession(); output goes to the console without a device, or
 * nowhere when `quiet` (background connects: the hub may not be kept).
 */
function sessionListeners(quiet: boolean): { ctx: { key: string | null; earlyRunning: boolean | null }; listeners: DeviceListeners } {
  const ctx = { key: null as string | null, earlyRunning: null as boolean | null };
  const out = (kind: "out" | "err" | "info", text: string) => {
    if (ctx.key || !quiet) useApp.getState().appendConsole(kind, text, ctx.key ?? undefined);
  };
  const listeners: DeviceListeners = {
    onDisconnect: () => { if (ctx.key) dropped(ctx.key); },
    onProgramStart: (info) => {
      if (!ctx.key) { ctx.earlyRunning = true; return; }
      useApp.getState().setRunning(ctx.key, true);
      log("info", `[${t("runs.log.programRunning", { path: info.path })}]\n`, ctx.key);
      liveProgramEvent(ctx.key, "start", info.path);
    },
    onProgramEnd: (info) => {
      if (!ctx.key) { ctx.earlyRunning = false; return; }
      liveProgramEvent(ctx.key, "end");
      useApp.getState().setRunning(ctx.key, false);
      log(info.ok ? "info" : "err", `[${info.ok ? t("runs.log.programEnded") : t("runs.log.programError")}${info.message ? ": " + info.message : ""}]\n`, ctx.key);
    },
    onStdout: (text) => out("out", text),
    onStderr: (text) => out("err", text),
    onEcho: (f) => out("info", formatEchoFrame(f) + "\n"),
    onRemote: (ev) => { if (ctx.key) applyRemoteEvent(ctx.key, ev); },
    onNet: (ev) => {
      out("info", `[${formatNetEvent(ev)}]\n`);
      if (ctx.key) liveNetEvent(ctx.key, ev);
    },
  };
  return { ctx, listeners };
}

const bleEchoOverUsb = () => useApp.getState().editorSettings.bleEchoOverUsb;

/**
 * Open the chooser (or reuse a permitted device), connect and add a session.
 * Resolves to the new device key, or null when cancelled / failed (logged).
 */
export async function connect(req: ConnectRequest): Promise<string | null> {
  const st = useApp.getState();
  st.setConnecting(1, null);
  const { ctx, listeners } = sessionListeners(false);
  try {
    const handle = await connectDevice(req, { bleEchoOverUsb, listeners });
    const k = deviceKey(handle.identity, handle.transport.kind);
    if (useApp.getState().devices[k]) {
      const name = deviceLabel(useApp.getState(), k);
      await handle.disconnect().catch(() => {});
      throw new Error(t("runs.alreadyConnected", { name }));
    }
    ctx.key = k;
    // Connected by hand: auto-reconnect may bring it back again.
    useApp.getState().setHeld(k, false);
    addSession(k, handle, ctx.earlyRunning ?? handle.program?.isRunning() ?? false, false);
    return k;
  } catch (e) {
    const msg = (e as Error).message;
    // Closing the chooser: BLE "User cancelled the requestDevice() chooser", serial "No port selected by the user".
    const cancelled = (e as Error).name === "NotFoundError" && /cancel|no port selected/i.test(msg);
    useApp.getState().setConnecting(-1, cancelled ? null : msg);
    if (!cancelled) log("err", `[${t("runs.log.connectFailed", { error: msg })}]\n`);
    // Unusable device (no / old HELLO): already disconnected, tell the user.
    if (e instanceof HandshakeError) void handshakeFailed(e);
    return null;
  }
}

/** Outcome of a background connect (see autoConnect()). */
export type AutoConnectResult =
  | { status: "connected"; key: string }
  /** A hub, but not one to keep (already connected / not wanted): closed again, its program left running. */
  | { status: "unwanted"; key: string }
  /** The device answered but can't be used (no / old HELLO). */
  | { status: "refused" }
  | { status: "failed"; error: string };

/**
 * Background connect to an already permitted BLE device / serial port (no
 * chooser, no dialogs, no "Connecting…" state, failures not logged). The hub
 * is kept only when `accept(key)` says so.
 */
export async function autoConnect(
  req: Pick<ConnectRequest, "kind" | "bleDevice" | "serialPort" | "signal" | "mock">,
  accept: (key: string) => boolean,
): Promise<AutoConnectResult> {
  const { ctx, listeners } = sessionListeners(true);
  let handle: DeviceHandle;
  try {
    handle = await connectDevice(req, { bleEchoOverUsb, listeners });
  } catch (e) {
    return e instanceof HandshakeError ? { status: "refused" } : { status: "failed", error: (e as Error).message };
  }
  const k = deviceKey(handle.identity, handle.transport.kind);
  if (useApp.getState().devices[k] || !accept(k)) {
    await handle.disconnect({ leaveRunning: true }).catch(() => {});
    return { status: "unwanted", key: k };
  }
  ctx.key = k;
  addSession(k, handle, ctx.earlyRunning ?? handle.program?.isRunning() ?? false, true);
  return { status: "connected", key: k };
}

/** Alert for a refused device; offers the firmware update page when the board has hosted firmware. */
async function handshakeFailed(e: HandshakeError): Promise<void> {
  const b = e.board;
  if (b) await loadFirmwareCatalog().catch(() => {});
  const hosted = b && firmwareFor(b.boardName, b.boardVersion);
  if (!b || !hosted) {
    await showAlert(t("runs.cantUseDevice"), e.message);
    return;
  }
  const choice = await showChoice(t("runs.cantUseDevice"), e.message, [
    { value: "close", label: t("workspace.close") },
    { value: "update", label: t("runs.updateFirmware"), kind: "primary" },
  ], "close");
  if (choice === "update") useApp.getState().openFirmwarePage({ ...b, lockBoard: true });
}

/** Devices whose firmware-update prompt was queued this session (background reconnects don't repeat it). */
const fwPrompted = new Set<string>();

function addSession(key: string, handle: DeviceHandle, running: boolean, auto: boolean): void {
  const st = useApp.getState();
  const id = handle.identity;
  st.addSession({
    key, handle, kind: handle.transport.kind, friendlyName: id.friendlyName, running, busy: false,
    live: EMPTY_LIVE, latestFw: null,
    transfer: null, transferCancel: false, transferController: null,
  });
  st.setLost(key, false);
  void checkFirmware(key, handle, auto);
  if (handle.transport.kind !== "mock") {
    st.rememberDevice({
      key, driverId: handle.driverId, kind: handle.transport.kind, friendlyName: id.friendlyName, chipId: id.chipId,
      transportName: id.transportName, transportId: id.transportId, lastSeen: new Date().toISOString(),
    });
  }
  if (!auto) st.setConnecting(-1, null);
  const device = deviceLabel(useApp.getState(), key);
  log("info", `[${auto ? t("runs.log.reconnected", { device }) : t("runs.log.connected", { device })}]\n`, key);
}

/** Look up newer firmware (the catalog is fetched on first use) and offer it. */
async function checkFirmware(key: string, handle: DeviceHandle, auto: boolean): Promise<void> {
  const latestFw = (await handle.firmware?.latestVersion()) ?? null;
  const st = useApp.getState();
  if (!latestFw || st.devices[key]?.handle !== handle) return;
  st.patchSession(key, { latestFw });
  // Every connect by hand re-checks: offer the update (App shows the queued prompts one by one).
  if (fwPromptsEnabled() && !(auto && fwPrompted.has(key))) {
    fwPrompted.add(key);
    st.queueFwPrompt(key);
  }
}

/** The link dropped (unplugged, out of range, powered off). */
function dropped(key: string): void {
  const st = useApp.getState();
  if (!st.devices[key]) return;
  const name = deviceLabel(st, key);
  remoteDeviceGone(key);
  st.removeSession(key);
  st.setLost(key, true);
  log("info", `[${name} disconnected]\n`, key);
}

export async function disconnect(key: string): Promise<void> {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) return;
  st.patchSession(key, { busy: true });
  // Disconnected on purpose: no auto-reconnect until it's connected by hand again.
  st.setHeld(key, true);
  try {
    await d.handle.disconnect();
  } catch { /* the link is closed either way */ }
  remoteDeviceGone(key);
  useApp.getState().removeSession(key);
}

export async function disconnectAll(): Promise<void> {
  await Promise.all(useApp.getState().deviceOrder.map(disconnect));
}

/** Stop the device's program. */
export async function stop(key: string): Promise<void> {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d?.handle.program) return;
  st.patchSession(key, { busy: true });
  try {
    await d.handle.program.stop();
    killLiveRun(key); // a live program stops here too (the hub ends its session)
    useApp.getState().setRunning(key, false);
    log("info", `[${t("runs.log.stop")}]\n`, key);
  } catch (e) {
    log("err", `[${t("runs.log.stopFailed", { error: (e as Error).message })}]\n`, key);
  } finally {
    useApp.getState().patchSession(key, { busy: false });
  }
}

/**
 * Rename a device (stored on the device; it re-advertises under the new name).
 * "" restores the device's default name. Throws with a user-facing message.
 */
export async function rename(key: string, name: string): Promise<void> {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) throw new Error(t("runs.notConnected"));
  if (!d.handle.naming) throw new Error(t("devices.cantRenameBody"));
  st.patchSession(key, { busy: true });
  try {
    const now = await d.handle.naming.setName(name);
    useApp.getState().patchSession(key, { friendlyName: now });
    const known = useApp.getState().knownDevices.find((k) => k.key === key);
    if (known) useApp.getState().rememberDevice({ ...known, friendlyName: now });
    log("info", `[${t("runs.log.renamed", { name: now })}]\n`, key);
  } finally {
    useApp.getState().patchSession(key, { busy: false });
  }
}

/** Already permitted BLE device / serial port matching a known device, if the browser exposes it. */
async function permittedLink(k: KnownDevice): Promise<Pick<ConnectRequest, "bleDevice" | "serialPort"> | null> {
  try {
    const bleId = k.bleId ?? (k.kind === "ble" ? k.transportId : undefined);
    if (k.kind === "ble" && bleId) {
      const dev = (await permittedBleDevices()).find((d) => d.id === bleId);
      if (dev) return { bleDevice: dev };
    }
    if (k.kind === "serial" && k.transportId && navigator.serial?.getPorts) {
      const prefix = k.transportId.replace(/#\d+$/, "");
      const ports = (await navigator.serial.getPorts()).filter((p) => {
        const i = p.getInfo();
        return i.usbVendorId !== undefined && `usb:${i.usbVendorId.toString(16)}:${(i.usbProductId ?? 0).toString(16)}` === prefix;
      });
      // Only unambiguous: two identical hubs can't be told apart before connecting.
      if (ports.length === 1 && !ports[0].readable) return { serialPort: ports[0] };
    }
  } catch { /* not permitted / unsupported */ }
  return null;
}

/**
 * Reconnect a known device: directly when the browser still permits it,
 * else through the chooser (BLE: filtered by its name).
 */
export async function reconnect(k: KnownDevice): Promise<string | null> {
  const link = await permittedLink(k);
  if (link) return connect({ kind: k.kind, ...link });
  return connect({ kind: k.kind, name: k.kind === "ble" ? k.friendlyName || k.transportName : undefined });
}
