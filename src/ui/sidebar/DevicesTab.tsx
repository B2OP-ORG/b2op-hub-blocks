import { Battery, Bluetooth, Cpu, MoreHorizontal, Play, Plug, RotateCw, Square, Usb, X } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, sessionList, useApp, type DeviceSession, type KnownDevice } from "../../state/store";
import { reconnect, stop } from "../../run/connections";
import { runOnDevice } from "../../run/deviceSync";
import { usePalette } from "../theme";
import { PanelHeader } from "../components/PanelHeader";
import { IconButton } from "../components/IconButton";
import { EmptyNote } from "../components/EmptyNote";
import { ListRow, RowDetail, RowLabel } from "../components/ListRow";
import { Button } from "../components/Button";
import { openContextMenu } from "../components/menuStore";
import { canConnectAny, connectMenu, deviceMenu } from "../actions/devices";
import { SectionTitle } from "../components/SectionTitle";

function LinkIcon({ kind, size = 12 }: { kind: string; size?: number }) {
  return kind === "ble" ? <Bluetooth size={size} /> : kind === "serial" ? <Usb size={size} /> : <Cpu size={size} />;
}

/** Firmware updater, preselecting the active device's board (if any). */
function openFirmwareUpdater(): void {
  const st = useApp.getState();
  const model = (st.activeDeviceKey ? st.devices[st.activeDeviceKey] : undefined)?.handle.identity.model;
  st.openFirmwarePage({ boardName: model?.name ?? "", boardVersion: model?.version ?? "" });
}

/** Connected devices (click = make active) and devices seen before (reconnect). */
export function DevicesTab() {
  const p = usePalette();
  const sessions = useApp(useShallow((s) => sessionList(s)));
  const known = useApp(useShallow((s) => s.knownDevices.filter((k) => !s.devices[k.key])));
  const connecting = useApp((s) => s.connecting > 0);
  const error = useApp((s) => s.connectionError);

  return (
    <div style={{ display: "flex", flexDirection: "column", flex: 1, minHeight: 0 }}>
      <PanelHeader title="Devices" subtitle={sessions.length ? `${sessions.length} connected` : undefined}>
        <IconButton title="Firmware updater…" onClick={openFirmwareUpdater}><Cpu size={14} /></IconButton>
        <IconButton title="Connect a device" disabled={!canConnectAny()} onClick={(e) => connectMenu(e.currentTarget)}><Plug size={14} /></IconButton>
      </PanelHeader>
      <div style={{ flex: 1, overflowY: "auto", paddingBottom: 16 }}>
        <div style={{ padding: "6px 10px" }}>
          <Button variant="primary" size="sm" disabled={!canConnectAny()} icon={<Plug size={13} />}
            onClick={(e) => connectMenu(e.currentTarget)} style={{ width: "100%", justifyContent: "center" }}>
            {connecting ? "Connecting…" : "Connect"}
          </Button>
          {!canConnectAny() && <div style={{ fontSize: 11, color: p.dimText, marginTop: 4 }}>This browser supports neither Web Bluetooth nor Web Serial. Use Chrome or Edge.</div>}
          {error && <div style={{ fontSize: 11, color: p.danger, marginTop: 4, overflowWrap: "anywhere" }}>{error}</div>}
        </div>
        {sessions.length === 0 && <EmptyNote>No hub connected. Connect one over Bluetooth or USB.</EmptyNote>}
        {sessions.map((d) => <DeviceRow key={d.key} d={d} />)}
        {known.length > 0 && (
          <>
            <div style={{ padding: "10px 10px 2px" }}><SectionTitle>Seen before</SectionTitle></div>
            {known.map((k) => <KnownRow key={k.key} k={k} />)}
          </>
        )}
      </div>
    </div>
  );
}

function DeviceRow({ d }: { d: DeviceSession }) {
  const p = usePalette();
  const label = useApp((s) => deviceLabel(s, d.key));
  const active = useApp((s) => s.activeDeviceKey === d.key);
  const projectTitle = useApp((s) => s.mfp.title);
  const roles = useApp((s) => {
    const b = s.bindingsFor(s.mfp.id);
    return s.mfp.targets.filter((t) => b[t.id] === d.key).map((t) => t.role).join(", ");
  });
  const id = d.handle.identity;
  const idle = !d.running && !d.busy && !d.transfer;
  const status = d.transfer ? "Transferring…" : d.running ? "Running" : d.busy ? "Busy…" : "Idle";
  const dot = d.running ? (p.dark ? "#ffd166" : "#b45309") : (p.dark ? "#4ade80" : "#15803d");

  return (
    <ListRow
      active={active} bar padX={10} gap={8}
      title={`${label} · ${id.model.name} · fw ${id.model.fw}${active ? " · active (Run / Upload target)" : " · click to make active"}`}
      onClick={() => useApp.getState().setActiveDevice(d.key)}
      onContextMenu={(e) => deviceMenu(e, d.key)}
    >
      <span style={{ width: 8, height: 8, borderRadius: "50%", background: dot, flexShrink: 0 }} />
      <div style={{ flex: 1, minWidth: 0 }}>
        <RowLabel style={{ fontWeight: 600, display: "flex", alignItems: "center", gap: 5 }}>
          <span style={{ display: "inline-flex", color: p.dimText }}><LinkIcon kind={d.kind} /></span>
          {label}
        </RowLabel>
        <RowDetail>
          {status}
          {d.live.batteryPct > 0 && <> · <Battery size={10} style={{ verticalAlign: -1 }} /> {d.live.batteryPct}%</>}
          {roles && <> · {roles}</>}
          {d.latestFw && (
            <> · <span
              role="button" tabIndex={0}
              style={{ color: p.warnText, cursor: "pointer", fontWeight: 600 }}
              title={`Firmware ${d.latestFw} available (installed ${id.model.fw})`}
              onClick={(e) => { e.stopPropagation(); useApp.getState().openFirmwarePage({ boardName: id.model.name, boardVersion: id.model.version }); }}
            >update</span></>
          )}
        </RowDetail>
      </div>
      {d.handle.program && (d.running
        ? <IconButton title="Stop" disabled={d.busy} onClick={(e) => { e.stopPropagation(); void stop(d.key); }}><Square size={13} /></IconButton>
        : <IconButton title={`Run "${projectTitle}" here`} disabled={!idle} onClick={(e) => { e.stopPropagation(); void runOnDevice(d.key); }}><Play size={13} /></IconButton>)}
      <IconButton title="More" onClick={(e) => { e.stopPropagation(); deviceMenu(e, d.key); }}><MoreHorizontal size={13} /></IconButton>
    </ListRow>
  );
}

function KnownRow({ k }: { k: KnownDevice }) {
  const p = usePalette();
  const label = useApp((s) => deviceLabel(s, k.key));
  const menu = (e: React.MouseEvent) => openContextMenu(e, [
    { label: "Reconnect", icon: <RotateCw size={13} />, onSelect: () => void reconnect(k) },
    { label: "Forget", icon: <X size={13} />, danger: true, onSelect: () => useApp.getState().forgetDevice(k.key) },
  ]);
  return (
    <ListRow padX={10} gap={8} title={`Last connected ${new Date(k.lastSeen).toLocaleString()} · click to reconnect`}
      onClick={() => void reconnect(k)} onContextMenu={menu}>
      <span style={{ width: 8, height: 8, borderRadius: "50%", border: `1px solid ${p.dimText}`, flexShrink: 0 }} />
      <div style={{ flex: 1, minWidth: 0, color: p.dimText }}>
        <RowLabel style={{ display: "flex", alignItems: "center", gap: 5 }}><LinkIcon kind={k.kind} />{label}</RowLabel>
      </div>
      <IconButton title="Forget" onClick={(e) => { e.stopPropagation(); useApp.getState().forgetDevice(k.key); }}><X size={13} /></IconButton>
    </ListRow>
  );
}
