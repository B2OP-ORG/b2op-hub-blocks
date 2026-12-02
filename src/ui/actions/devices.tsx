// Device flows shared by the Devices tab, Inspector, tab bar and explorer.

import { Bluetooth, Cpu, Info, Pencil, Play, Plug, Power, Search, Square, Tag, Upload, Usb } from "lucide-react";
import { bleUnavailable } from "../../device/transport/ble";
import { serialSupported } from "../../device/transport/serial";
import { driversFor } from "../../device/drivers";
import { formatProtoVersion } from "../../device/protocol";
import type { MockBoard } from "../../device/sim/mockFrames";
import { connect, disconnect, rename, stop } from "../../run/connections";
import { runOnDevice, runProjectFile, uploadProject } from "../../run/deviceSync";
import { runnableKeys } from "../../run/runPlan";
import { deviceLabel, useApp } from "../../state/store";
import { openContextMenu, openMenuAt, type MenuItem } from "../components/menuStore";
import { showAlert, showList, showPrompt } from "../dialog";

/** Why a link kind can't be used now (null: it can). */
export function linkUnavailable(kind: "ble" | "serial"): string | null {
  if (driversFor(kind).length === 0) return "No device type supports this link";
  if (kind === "ble") return bleUnavailable();
  return serialSupported() ? null : "Web Serial unsupported in this browser";
}

/** Ask for a name, then open the Bluetooth chooser listing only devices with that name. */
export async function connectByNameFlow(): Promise<void> {
  const name = await showPrompt("Connect to a hub by name", "", {
    body: "Only hubs whose name is (or starts with) this are listed. Useful when many hubs are around.",
    placeholder: "e.g. Rex",
    confirmLabel: "Search",
    validate: (v) => (v.trim() ? null : "Enter a name."),
  });
  if (name) await connect({ kind: "ble", name: name.trim() });
}

/** Connect menu: Bluetooth / USB / by name (+ simulated hub in dev builds). */
export function connectMenu(el: HTMLElement): void {
  const ble = linkUnavailable("ble");
  const serial = linkUnavailable("serial");
  openMenuAt(el, [
    { label: "Bluetooth", icon: <Bluetooth size={13} />, disabled: !!ble, hint: ble ?? undefined, onSelect: () => void connect({ kind: "ble" }) },
    { label: "USB Serial", icon: <Usb size={13} />, disabled: !!serial, hint: serial ?? undefined, onSelect: () => void connect({ kind: "serial" }) },
    { label: "Bluetooth: hub by name…", icon: <Search size={13} />, disabled: !!ble, hint: ble ?? undefined, onSelect: () => void connectByNameFlow() },
    import.meta.env.DEV && "separator",
    import.meta.env.DEV && { label: "Simulated hub (dev)", icon: <Cpu size={13} />, onSelect: () => void simulatedHub("hub") },
    import.meta.env.DEV && { label: "Simulated generic ESP32-S3 (dev)", icon: <Cpu size={13} />, onSelect: () => void simulatedHub("generic") },
  ]);
}

let simCount = 0;
function simulatedHub(board: MockBoard): Promise<string | null> {
  const n = ++simCount;
  const name = board === "generic" ? `Sim S3 ${n}` : `Sim ${n}`;
  return connect({ kind: "mock", mock: { name, board, chipId: `00000000${(0xF000 + n).toString(16).toUpperCase()}`.slice(-12) } });
}

/** Whether every Connect option is unavailable (shows a hint instead of a menu). */
export function canConnectAny(): boolean {
  return !linkUnavailable("ble") || !linkUnavailable("serial") || import.meta.env.DEV;
}

/** Rename a device (stored on the hub). */
export async function renameDeviceFlow(key: string): Promise<void> {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) return;
  if (!d.handle.naming) {
    await showAlert("Can't rename", "This hub's firmware can't store a name. Update the hub firmware (protocol 1.3 or newer).");
    return;
  }
  const max = d.handle.naming.maxBytes;
  const name = await showPrompt(`Rename ${deviceLabel(st, key)}`, d.friendlyName, {
    body: "The name is stored on the hub and shown when connecting. Leave empty for the hub's default name.",
    confirmLabel: "Rename",
    validate: (v) => {
      if (new TextEncoder().encode(v.trim()).length > max) return `At most ${max} bytes.`;
      return [...v].some((c) => c.charCodeAt(0) < 0x20) ? "No control characters." : null;
    },
  });
  if (name === null) return;
  try {
    await rename(key, name.trim());
  } catch (e) {
    await showAlert("Rename failed", (e as Error).message);
  }
}

/** Bind a device to one of the active project's roles. */
export async function bindDeviceToRoleFlow(key: string): Promise<void> {
  const st = useApp.getState();
  const p = st.mfp;
  if (p.targets.length === 0) {
    await showAlert("No roles", `Project "${p.title}" has no roles. Add them with Run ▾ → Configure roles.`);
    return;
  }
  const bindings = st.bindingsFor(p.id);
  const role = await showList(`Role of ${deviceLabel(st, key)} in "${p.title}"`, [
    ...p.targets.map((t) => ({
      value: t.id, label: t.role, detail: t.entry + (bindings[t.id] && bindings[t.id] !== key ? ` · now ${deviceLabel(st, bindings[t.id])}` : ""),
      current: bindings[t.id] === key,
    })),
    { value: "\u0000none", label: "No role", detail: "Unbind this hub from every role" },
  ]);
  if (role === null) return;
  for (const t of p.targets) if (bindings[t.id] === key) st.bindRole(p.id, t.id, null);
  if (role !== "\u0000none") st.bindRole(p.id, role, key);
}

/** Device details (identity, firmware, protocol). */
export async function showDeviceInfo(key: string): Promise<void> {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) return;
  const id = d.handle.identity;
  const rows: [string, string][] = [
    ["Name", d.friendlyName || "(none)"],
    ["Chip id", id.chipId || "(unknown)"],
    ["Link", `${d.kind === "ble" ? "Bluetooth" : d.kind === "serial" ? "USB" : "Simulated"} · ${id.transportName}`],
    ["Board", `${id.model.name} ${id.model.version}`.trim()],
    ["Firmware", id.model.fw + (d.latestFw ? ` (update ${d.latestFw} available)` : "")],
    ...(id.protocolVersion ? [["Protocol", formatProtoVersion(id.protocolVersion)] as [string, string]] : []),
    ...(d.handle.profile ? [
      ["Features", d.handle.profile.features.join(", ") || "(none)"] as [string, string],
      ["Pins", d.handle.profile.pins.length ? `${d.handle.profile.pins.length} GPIOs` : "(none)"] as [string, string],
    ] : []),
  ];
  await showAlert(deviceLabel(st, key), (
    <table style={{ fontSize: 12, borderCollapse: "collapse" }}>
      <tbody>{rows.map(([k, v]) => <tr key={k}><td style={{ paddingRight: 12, opacity: 0.7 }}>{k}</td><td>{v}</td></tr>)}</tbody>
    </table>
  ));
}

/** Context menu of a connected device. */
export function deviceMenu(e: React.MouseEvent, key: string): void {
  const st = useApp.getState();
  const d = st.devices[key];
  if (!d) return;
  const h = d.handle;
  const idle = !d.running && !d.busy && !d.transfer;
  openContextMenu(e, [
    h.program && { label: `Run "${st.mfp.title}" here`, icon: <Play size={13} />, disabled: !idle, onSelect: () => void runOnDevice(key) },
    h.program && { label: "Run active file here", icon: <Play size={13} />, disabled: !idle, onSelect: () => void runProjectFile(undefined, key) },
    h.program && { label: "Stop", icon: <Square size={13} />, disabled: !d.running, onSelect: () => void stop(key) },
    h.files && { label: `Upload "${st.mfp.title}" here`, icon: <Upload size={13} />, disabled: !idle, onSelect: () => void uploadProject(st.mfp.id, "changed", [key]) },
    "separator",
    h.program && { label: "Role in this project…", icon: <Tag size={13} />, onSelect: () => void bindDeviceToRoleFlow(key) },
    { label: "Rename…", icon: <Pencil size={13} />, disabled: !h.naming || d.busy, hint: h.naming ? undefined : "update firmware", onSelect: () => void renameDeviceFlow(key) },
    { label: "Make active", icon: <Plug size={13} />, disabled: st.activeDeviceKey === key, onSelect: () => st.setActiveDevice(key) },
    { label: "Open in Inspector", icon: <Search size={13} />, onSelect: () => { st.setInspectorPin(key); st.openSidebarTab("inspector"); } },
    { label: "Details", icon: <Info size={13} />, onSelect: () => void showDeviceInfo(key) },
    h.firmware && { label: d.latestFw ? `Update firmware to ${d.latestFw}…` : "Firmware updater…", icon: <Cpu size={13} />, onSelect: () => st.openFirmwarePage({ boardName: h.identity.model.name, boardVersion: h.identity.model.version }) },
    "separator",
    { label: "Disconnect", icon: <Power size={13} />, danger: true, disabled: d.busy, onSelect: () => void disconnect(key) },
  ]);
}

/** "Run on <device>" items for menus (one per connected runnable device). */
export function runOnItems(run: (key: string) => void, label = (name: string) => `Run on ${name}`): MenuItem[] {
  const st = useApp.getState();
  return runnableKeys().map((k) => ({
    label: label(deviceLabel(st, k)),
    icon: <Play size={13} />,
    disabled: !!st.devices[k]?.running || !!st.devices[k]?.transfer,
    hint: st.devices[k]?.running ? "running" : undefined,
    onSelect: () => run(k),
  }));
}
