// Connect / disconnect / rename devices and wire their events into the store.
// One DeviceSession per connected device, keyed by its device key.

import { connectDevice, deviceKey, type ConnectRequest, type DeviceHandle } from "../device/drivers";
import { HandshakeError, formatEchoFrame, formatNetValue, type NetEvent } from "../device/protocol";
import { showAlert, showChoice } from "../ui/dialog/api";
import { firmwareFor } from "../device/firmwareCatalog";
import { EMPTY_LIVE, deviceLabel, useApp, type KnownDevice } from "../state/store";
import { applyRemoteEvent, remoteDeviceGone } from "../remote/session";
import { fwPromptsEnabled } from "../ui/settings/constants";
import { t } from "../i18n";

const log = (kind: "info" | "err", text: string, key?: string) => useApp.getState().appendConsole(kind, text, key);

/**
 * Open the chooser (or reuse a permitted device), connect and add a session.
 * Resolves to the new device key, or null when cancelled / failed (logged).
 */

/** Console line for a hub.net message the program sent / received. */
function formatNetEvent(ev: NetEvent): string {
  const value = ev.value === null ? "" : ` = ${formatNetValue(ev.value)}`;
  if (ev.received) return t("runs.log.netReceived", { name: ev.name, value, peer: ev.peer });
  return ev.peer ? t("runs.log.netSentTo", { name: ev.name, value, peer: ev.peer }) : t("runs.log.netSent", { name: ev.name, value });
}

export async function connect(req: ConnectRequest): Promise<string | null> {
  const st = useApp.getState();
  st.setConnecting(1, null);
  // Events can arrive during the handshake, before the key is known.
  let key: string | null = null;
  let earlyRunning: boolean | null = null;
  try {
    const handle = await connectDevice(req, {
      bleEchoOverUsb: () => useApp.getState().editorSettings.bleEchoOverUsb,
      listeners: {
        onDisconnect: () => { if (key) dropped(key); },
        onProgramStart: (info) => {
          if (!key) { earlyRunning = true; return; }
          useApp.getState().setRunning(key, true);
          log("info", `[${t("runs.log.programRunning", { path: info.path })}]\n`, key);
        },
        onProgramEnd: (info) => {
          if (!key) { earlyRunning = false; return; }
          useApp.getState().setRunning(key, false);
          log(info.ok ? "info" : "err", `[${info.ok ? t("runs.log.programEnded") : t("runs.log.programError")}${info.message ? ": " + info.message : ""}]\n`, key);
        },
        onStdout: (t) => useApp.getState().appendConsole("out", t, key ?? undefined),
        onStderr: (t) => useApp.getState().appendConsole("err", t, key ?? undefined),
        onEcho: (f) => log("info", formatEchoFrame(f) + "\n", key ?? undefined),
        onRemote: (ev) => { if (key) applyRemoteEvent(key, ev); },
        onNet: (ev) => log("info", `[${formatNetEvent(ev)}]\n`, key ?? undefined),
      },
    });
    const k = deviceKey(handle.identity, handle.transport.kind);
    if (useApp.getState().devices[k]) {
      const name = deviceLabel(useApp.getState(), k);
      await handle.disconnect().catch(() => {});
      throw new Error(t("runs.alreadyConnected", { name }));
    }
    key = k;
    addSession(k, handle, earlyRunning ?? handle.program?.isRunning() ?? false);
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

/** Alert for a refused device; offers the firmware update page when the board has hosted firmware. */
async function handshakeFailed(e: HandshakeError): Promise<void> {
  const b = e.board;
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

function addSession(key: string, handle: DeviceHandle, running: boolean): void {
  const st = useApp.getState();
  const id = handle.identity;
  const latestFw = handle.firmware?.latestVersion() ?? null;
  st.addSession({
    key, handle, kind: handle.transport.kind, friendlyName: id.friendlyName, running, busy: false,
    live: EMPTY_LIVE, latestFw,
    transfer: null, transferCancel: false, transferController: null,
  });
  // Every connect re-checks: offer the update (App shows the queued prompts one by one).
  if (latestFw && fwPromptsEnabled()) st.queueFwPrompt(key);
  if (handle.transport.kind !== "mock") {
    st.rememberDevice({
      key, driverId: handle.driverId, kind: handle.transport.kind, friendlyName: id.friendlyName, chipId: id.chipId,
      transportName: id.transportName, transportId: id.transportId, lastSeen: new Date().toISOString(),
    });
  }
  st.setConnecting(-1, null);
  log("info", `[${t("runs.log.connected", { device: deviceLabel(useApp.getState(), key) })}]\n`, key);
}

/** The link dropped (unplugged, out of range, powered off). */
function dropped(key: string): void {
  const st = useApp.getState();
  if (!st.devices[key]) return;
  const name = deviceLabel(st, key);
  remoteDeviceGone(key);
  st.removeSession(key);
  log("info", `[${name} disconnected]\n`, key);
}

export async function disconnect(key: string): Promise<void> {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) return;
  st.patchSession(key, { busy: true });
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
    if (k.kind === "ble" && k.transportId && navigator.bluetooth?.getDevices) {
      const dev = (await navigator.bluetooth.getDevices()).find((d) => d.id === k.transportId);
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
