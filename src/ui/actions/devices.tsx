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
import { t } from "../../i18n";

/** Why a link kind can't be used now (null: it can). */
export function linkUnavailable(kind: "ble" | "serial"): string | null {
  if (driversFor(kind).length === 0) return t("devices.noDriver");
  if (kind === "ble") return bleUnavailable();
  return serialSupported() ? null : t("devices.noWebSerial");
}

/** Ask for a name, then open the Bluetooth chooser listing only devices with that name. */
export async function connectByNameFlow(): Promise<void> {
  const name = await showPrompt(t("devices.byNameTitle"), "", {
    body: t("devices.byNameBody"),
    placeholder: t("devices.byNamePlaceholder"),
    confirmLabel: t("devices.search"),
    validate: (v) => (v.trim() ? null : t("devices.enterName")),
  });
  if (name) await connect({ kind: "ble", name: name.trim() });
}

/** Connect menu: Bluetooth / USB / by name (+ simulated hub in dev builds). */
export function connectMenu(el: HTMLElement): void {
  const ble = linkUnavailable("ble");
  const serial = linkUnavailable("serial");
  openMenuAt(el, [
    { label: t("devices.bluetooth"), icon: <Bluetooth size={13} />, disabled: !!ble, hint: ble ?? undefined, onSelect: () => void connect({ kind: "ble" }) },
    { label: t("devices.usbSerial"), icon: <Usb size={13} />, disabled: !!serial, hint: serial ?? undefined, onSelect: () => void connect({ kind: "serial" }) },
    { label: t("devices.byName"), icon: <Search size={13} />, disabled: !!ble, hint: ble ?? undefined, onSelect: () => void connectByNameFlow() },
    import.meta.env.DEV && "separator",
    import.meta.env.DEV && { label: "Simulated hub (dev)", icon: <Cpu size={13} />, onSelect: () => void simulatedHub("hub") }, // i18n-ignore: dev only
    import.meta.env.DEV && { label: "Simulated generic ESP32-S3 (dev)", icon: <Cpu size={13} />, onSelect: () => void simulatedHub("generic") }, // i18n-ignore: dev only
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
    await showAlert(t("devices.cantRename"), t("devices.cantRenameBody"));
    return;
  }
  const max = d.handle.naming.maxBytes;
  const name = await showPrompt(t("devices.renameTitle", { device: deviceLabel(st, key) }), d.friendlyName, {
    body: t("devices.renameBody"),
    confirmLabel: t("common.rename"),
    validate: (v) => {
      if (new TextEncoder().encode(v.trim()).length > max) return t("devices.maxBytes", { max });
      return [...v].some((c) => c.charCodeAt(0) < 0x20) ? t("devices.noControlChars") : null;
    },
  });
  if (name === null) return;
  try {
    await rename(key, name.trim());
  } catch (e) {
    await showAlert(t("devices.renameFailed"), (e as Error).message);
  }
}

/** Bind a device to one of the active project's roles. */
export async function bindDeviceToRoleFlow(key: string): Promise<void> {
  const st = useApp.getState();
  const p = st.mfp;
  if (p.targets.length === 0) {
    await showAlert(t("devices.noRoles"), t("devices.noRolesBody", { project: p.title }));
    return;
  }
  const bindings = st.bindingsFor(p.id);
  const role = await showList(t("devices.roleOf", { device: deviceLabel(st, key), project: p.title }), [
    ...p.targets.map((tg) => ({
      value: tg.id, label: tg.role, detail: tg.entry + (bindings[tg.id] && bindings[tg.id] !== key ? t("devices.nowBound", { device: deviceLabel(st, bindings[tg.id]) }) : ""),
      current: bindings[tg.id] === key,
    })),
    { value: "\u0000none", label: t("devices.noRole"), detail: t("devices.noRoleDetail") },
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
    [t("devices.info.name"), d.friendlyName || t("devices.info.none")],
    [t("devices.info.chipId"), id.chipId || t("devices.info.unknown")],
    [t("devices.info.link"), `${d.kind === "ble" ? t("devices.bluetooth") : d.kind === "serial" ? t("devices.usb") : t("devices.simulated")} · ${id.transportName}`],
    [t("devices.info.board"), `${id.model.name} ${id.model.version}`.trim()],
    [t("devices.info.firmware"), id.model.fw + (d.latestFw ? t("devices.info.updateAvailable", { version: d.latestFw }) : "")],
    ...(id.protocolVersion ? [[t("devices.info.protocol"), formatProtoVersion(id.protocolVersion)] as [string, string]] : []),
    ...(d.handle.profile ? [
      [t("devices.info.features"), d.handle.profile.features.join(", ") || t("devices.info.none")] as [string, string],
      [t("devices.info.pins"), d.handle.profile.pins.length ? t("devices.info.gpioCount", { count: d.handle.profile.pins.length }) : t("devices.info.none")] as [string, string],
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
    h.program && { label: t("devices.runHere", { project: st.mfp.title }), icon: <Play size={13} />, disabled: !idle, onSelect: () => void runOnDevice(key) },
    h.program && { label: t("devices.runActiveFileHere"), icon: <Play size={13} />, disabled: !idle, onSelect: () => void runProjectFile(undefined, key) },
    h.program && { label: t("common.stop"), icon: <Square size={13} />, disabled: !d.running, onSelect: () => void stop(key) },
    h.files && { label: t("devices.uploadHere", { project: st.mfp.title }), icon: <Upload size={13} />, disabled: !idle, onSelect: () => void uploadProject(st.mfp.id, "changed", [key]) },
    "separator",
    h.program && { label: t("devices.roleInProject"), icon: <Tag size={13} />, onSelect: () => void bindDeviceToRoleFlow(key) },
    { label: t("common.renameEllipsis"), icon: <Pencil size={13} />, disabled: !h.naming || d.busy, hint: h.naming ? undefined : t("devices.updateFirmwareHint"), onSelect: () => void renameDeviceFlow(key) },
    { label: t("devices.makeActive"), icon: <Plug size={13} />, disabled: st.activeDeviceKey === key, onSelect: () => st.setActiveDevice(key) },
    { label: t("devices.openInInspector"), icon: <Search size={13} />, onSelect: () => { st.setInspectorPin(key); st.openSidebarTab("inspector"); } },
    { label: t("devices.details"), icon: <Info size={13} />, onSelect: () => void showDeviceInfo(key) },
    h.firmware && { label: d.latestFw ? t("devices.updateFirmwareTo", { version: d.latestFw }) : t("devices.firmwareUpdater"), icon: <Cpu size={13} />, onSelect: () => st.openFirmwarePage({ boardName: h.identity.model.name, boardVersion: h.identity.model.version }) },
    "separator",
    { label: t("devices.disconnect"), icon: <Power size={13} />, danger: true, disabled: d.busy, onSelect: () => void disconnect(key) },
  ]);
}

/** "Run on <device>" items for menus (one per connected runnable device). */
export function runOnItems(run: (key: string) => void, label: (name: string) => string = (name) => t("devices.runOn", { device: name })): MenuItem[] {
  const st = useApp.getState();
  return runnableKeys().map((k) => ({
    label: label(deviceLabel(st, k)),
    icon: <Play size={13} />,
    disabled: !!st.devices[k]?.running || !!st.devices[k]?.transfer,
    hint: st.devices[k]?.running ? "running" : undefined,
    onSelect: () => run(k),
  }));
}
