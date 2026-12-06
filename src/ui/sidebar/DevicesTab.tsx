import { Battery, Bluetooth, ChevronDown, Cpu, FileCode2, MoreHorizontal, Play, Plug, RotateCw, Square, Usb, X } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, sessionList, useApp, type DeviceSession, type KnownDevice } from "../../state/store";
import { reconnect, stop } from "../../run/connections";
import { useAutoConnect } from "../../run/autoConnect";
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
import { assignUnassignedFlow, dismissUnassigned, hubFileMenu, hubName } from "../actions/hubs";
import { bindingOf, chipIdOfKey, keyOfChip } from "../../project/hubBindings";
import type { HubBinding, UnassignedEntry } from "../../project/format";
import { currentLanguage, t } from "../../i18n";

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
  // Bound hubs of the project that aren't connected get their own section (not "Seen before").
  const away = useApp(useShallow((s) => s.mfp.hubs.filter((h) => !s.devices[keyOfChip(h.chipId)])));
  const known = useApp(useShallow((s) => s.knownDevices.filter((k) => !s.devices[k.key] && !bindingOf(s.mfp, chipIdOfKey(k.key)))));
  const unassigned = useApp((s) => s.mfp.unassigned);
  const connecting = useApp((s) => s.connecting > 0);
  const error = useApp((s) => s.connectionError);

  return (
    <div style={{ display: "flex", flexDirection: "column", flex: 1, minHeight: 0 }}>
      <PanelHeader title={t("sidebar.tabs.devices")} subtitle={sessions.length ? t("devices.connectedCount", { count: sessions.length }) : undefined}>
        <IconButton title={t("devices.firmwareUpdater")} onClick={openFirmwareUpdater}><Cpu size={14} /></IconButton>
        <IconButton title={t("devices.connectDevice")} disabled={!canConnectAny()} onClick={(e) => connectMenu(e.currentTarget)}><Plug size={14} /></IconButton>
      </PanelHeader>
      <div style={{ flex: 1, overflowY: "auto", paddingBottom: 16 }}>
        <div style={{ padding: "6px 10px" }}>
          <Button variant="primary" size="sm" disabled={!canConnectAny()} icon={<Plug size={13} />}
            onClick={(e) => connectMenu(e.currentTarget)} style={{ width: "100%", justifyContent: "center" }}>
            {connecting ? t("devices.connecting") : t("devices.connect")}
          </Button>
          {!canConnectAny() && <div style={{ fontSize: 11, color: p.dimText, marginTop: 4 }}>{t("devices.unsupportedBrowser")}</div>}
          {error && <div style={{ fontSize: 11, color: p.danger, marginTop: 4, overflowWrap: "anywhere" }}>{error}</div>}
        </div>
        {sessions.length === 0 && <EmptyNote>{t("devices.noneConnected")}</EmptyNote>}
        {sessions.map((d) => <DeviceRow key={d.key} d={d} />)}
        {away.length > 0 && (
          <>
            <div style={{ padding: "10px 10px 2px" }}><SectionTitle>{t("hubs.projectHubs")}</SectionTitle></div>
            {away.map((h) => <AwayRow key={h.chipId} h={h} />)}
          </>
        )}
        {!!unassigned?.length && (
          <>
            <div style={{ padding: "10px 10px 2px" }}><SectionTitle>{t("hubs.waiting")}</SectionTitle></div>
            {unassigned.map((u, i) => <UnassignedRow key={i} u={u} />)}
          </>
        )}
        {known.length > 0 && (
          <>
            <div style={{ padding: "10px 10px 2px" }}><SectionTitle>{t("devices.seenBefore")}</SectionTitle></div>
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
  const id = d.handle.identity;
  const idle = !d.running && !d.busy && !d.transfer;
  const status = d.transfer ? t("devices.status.transferring") : d.running ? t("devices.status.running") : d.busy ? t("devices.status.busy") : t("devices.status.idle");
  const dot = d.running ? (p.dark ? "#ffd166" : "#b45309") : (p.dark ? "#4ade80" : "#15803d");

  return (
    <ListRow
      active={active} bar padX={10} gap={8}
      title={t(active ? "devices.rowTitleActive" : "devices.rowTitle", { label, model: id.model.name, fw: id.model.fw })}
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
          {d.latestFw && (
            <> · <span
              role="button" tabIndex={0}
              style={{ color: p.warnText, cursor: "pointer", fontWeight: 600 }}
              title={t("devices.fwAvailable", { latest: d.latestFw, installed: id.model.fw })}
              onClick={(e) => { e.stopPropagation(); useApp.getState().openFirmwarePage({ boardName: id.model.name, boardVersion: id.model.version }); }}
            >{t("devices.update")}</span></>
          )}
        </RowDetail>
        {d.handle.program && chipIdOfKey(d.key) && <RunsChip chipId={chipIdOfKey(d.key)!} label={label} />}
      </div>
      {d.handle.program && (d.running
        ? <IconButton title={t("common.stop")} disabled={d.busy} onClick={(e) => { e.stopPropagation(); void stop(d.key); }}><Square size={13} /></IconButton>
        : <IconButton title={t("devices.runHere", { project: projectTitle })} disabled={!idle} onClick={(e) => { e.stopPropagation(); void runOnDevice(d.key); }}><Play size={13} /></IconButton>)}
      <IconButton title={t("common.more")} onClick={(e) => { e.stopPropagation(); deviceMenu(e, d.key); }}><MoreHorizontal size={13} /></IconButton>
    </ListRow>
  );
}

/** "▸ a.py ▾": the file a hub runs in the active project; click to change it. */
function RunsChip({ chipId, label }: { chipId: string; label: string }) {
  const p = usePalette();
  const entry = useApp((s) => bindingOf(s.mfp, chipId)?.entry);
  const missing = useApp((s) => !!entry && !s.mfp.files.some((f) => f.name === entry));
  return (
    <button
      type="button"
      aria-label={t("hubs.hubFileAria", { hub: label })}
      title={entry ? t("hubs.boundTitle", { file: entry }) : t("hubs.defaultMainTitle")}
      onClick={(e) => { e.stopPropagation(); hubFileMenu(e.currentTarget, chipId); }}
      style={{
        display: "inline-flex", alignItems: "center", gap: 4, maxWidth: "100%", marginTop: 3, padding: "1px 6px",
        borderRadius: 4, border: `1px solid ${missing ? p.warnBorder : entry ? p.border : "transparent"}`,
        background: missing ? p.warnBg : entry ? p.surface : "transparent",
        color: missing ? p.warnText : entry ? p.text : p.dimText, fontSize: 11, cursor: "pointer",
      }}
    >
      <FileCode2 size={11} style={{ flex: "none" }} />
      <span style={{ overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}>
        {entry ? (missing ? t("hubs.missingFile", { file: entry }) : entry) : t("hubs.defaultMain")}
      </span>
      <ChevronDown size={11} style={{ flex: "none" }} />
    </button>
  );
}

/** A bound hub of the active project that isn't connected (click: reconnect when seen before). */
function AwayRow({ h }: { h: HubBinding }) {
  const p = usePalette();
  const name = useApp((s) => { void s.knownDevices; void s.mfp.hubs; return hubName(h.chipId); });
  const known = useApp((s) => s.knownDevices.find((k) => k.key === keyOfChip(h.chipId)));
  const watched = useAutoConnect((s) => s.watched.includes(keyOfChip(h.chipId)));
  const menu = (e: React.MouseEvent) => openContextMenu(e, [
    known && { label: t("devices.reconnect"), icon: <RotateCw size={13} />, onSelect: () => void reconnect(known) },
    { label: t("hubs.removeHub"), icon: <X size={13} />, danger: true, onSelect: () => useApp.getState().bindHub(h.chipId, null) },
  ]);
  return (
    <ListRow padX={10} gap={8} title={t("hubs.awayTitle", { hub: name, file: h.entry })}
      onClick={() => { if (known) void reconnect(known); }} onContextMenu={menu}>
      <span style={{ width: 8, height: 8, borderRadius: "50%", border: `1px solid ${p.dimText}`, flexShrink: 0 }} />
      <div style={{ flex: 1, minWidth: 0 }}>
        <RowLabel style={{ display: "flex", alignItems: "center", gap: 5, color: p.dimText }}>
          {known && <LinkIcon kind={known.kind} />}{name}
        </RowLabel>
        <RowDetail>{watched ? t("hubs.reconnectsWhenFound") : t("hubs.notConnected")}</RowDetail>
        <RunsChip chipId={h.chipId} label={name} />
      </div>
      <IconButton title={t("common.more")} onClick={(e) => { e.stopPropagation(); menu(e); }}><MoreHorizontal size={13} /></IconButton>
    </ListRow>
  );
}

/** A file of an old role whose hub this browser didn't know. */
function UnassignedRow({ u }: { u: UnassignedEntry }) {
  return (
    <ListRow padX={10} gap={8} title={t("hubs.waitingTitle", { role: u.name })} onClick={() => void assignUnassignedFlow(u)}>
      <FileCode2 size={13} style={{ flexShrink: 0 }} />
      <div style={{ flex: 1, minWidth: 0 }}>
        <RowLabel>{u.entry}</RowLabel>
        <RowDetail>{t("hubs.waitingDetail", { role: u.name })}</RowDetail>
      </div>
      <Button size="sm" onClick={(e) => { e.stopPropagation(); void assignUnassignedFlow(u); }}>{t("hubs.pickHub")}</Button>
      <IconButton title={t("hubs.dismiss")} onClick={(e) => { e.stopPropagation(); dismissUnassigned(u); }}><X size={13} /></IconButton>
    </ListRow>
  );
}

function KnownRow({ k }: { k: KnownDevice }) {
  const p = usePalette();
  const label = useApp((s) => deviceLabel(s, k.key));
  const watched = useAutoConnect((s) => s.watched.includes(k.key));
  const menu = (e: React.MouseEvent) => openContextMenu(e, [
    { label: t("devices.reconnect"), icon: <RotateCw size={13} />, onSelect: () => void reconnect(k) },
    { label: t("devices.forget"), icon: <X size={13} />, danger: true, onSelect: () => useApp.getState().forgetDevice(k.key) },
  ]);
  return (
    <ListRow padX={10} gap={8} title={t("devices.lastConnected", { when: new Date(k.lastSeen).toLocaleString(currentLanguage()) })}
      onClick={() => void reconnect(k)} onContextMenu={menu}>
      <span style={{ width: 8, height: 8, borderRadius: "50%", border: `1px solid ${p.dimText}`, flexShrink: 0 }} />
      <div style={{ flex: 1, minWidth: 0, color: p.dimText }}>
        <RowLabel style={{ display: "flex", alignItems: "center", gap: 5 }}><LinkIcon kind={k.kind} />{label}</RowLabel>
        {watched && <RowDetail>{t("devices.reconnectsWhenFound")}</RowDetail>}
      </div>
      <IconButton title={t("devices.forget")} onClick={(e) => { e.stopPropagation(); useApp.getState().forgetDevice(k.key); }}><X size={13} /></IconButton>
    </ListRow>
  );
}
