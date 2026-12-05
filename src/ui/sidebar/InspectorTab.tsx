import { useState } from "react";
import { ChevronDown, ChevronRight, Pin, PinOff, Zap } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, useApp } from "../../state/store";
import { usePalette } from "../theme";
import { PanelHeader } from "../components/PanelHeader";
import { IconButton } from "../components/IconButton";
import { EmptyNote } from "../components/EmptyNote";
import { Select } from "../components/Select";
import { DevicePanel } from "../device/DevicePanel";
import { DeviceFilesPanel } from "./DeviceFilesPanel";
import { t } from "../../i18n";

/**
 * One device's live readings and SD card. Follows the active device unless
 * pinned to another one.
 */
export function InspectorTab({ active }: { active: boolean }) {
  const p = usePalette();
  const keys = useApp(useShallow((s) => s.deviceOrder));
  const labels = useApp(useShallow((s) => s.deviceOrder.map((k) => deviceLabel(s, k))));
  const pin = useApp((s) => (s.inspectorPin && s.devices[s.inspectorPin] ? s.inspectorPin : null));
  const activeKey = useApp((s) => s.activeDeviceKey);
  const key = pin ?? activeKey;
  const d = useApp((s) => (key ? s.devices[key] : undefined));
  const liveMode = useApp((s) => s.mfp.settings.liveMode);
  const updateSettings = useApp((s) => s.updateSettings);
  const setPin = useApp((s) => s.setInspectorPin);
  const [open, setOpen] = useState({ live: true, files: true });

  const subtitle = d ? `${d.handle.identity.model.name}${d.handle.identity.model.version ? ` ${d.handle.identity.model.version}` : ""} · fw ${d.handle.identity.model.fw}` : undefined;

  const section = (id: "live" | "files", title: string, extra: React.ReactNode, body: React.ReactNode, grow: boolean) => (
    <div style={{ display: "flex", flexDirection: "column", minHeight: 0, flex: open[id] && grow ? 1 : "0 0 auto", borderTop: `1px solid ${p.border}` }}>
      <div
        role="button" tabIndex={0}
        onClick={() => setOpen((o) => ({ ...o, [id]: !o[id] }))}
        onKeyDown={(e) => { if (e.key === "Enter" || e.key === " ") { e.preventDefault(); setOpen((o) => ({ ...o, [id]: !o[id] })); } }}
        style={{ display: "flex", alignItems: "center", gap: 4, padding: "4px 8px", cursor: "pointer", fontSize: 11, fontWeight: 700, letterSpacing: 0.4, textTransform: "uppercase", color: p.dimText, userSelect: "none" }}
      >
        {open[id] ? <ChevronDown size={12} /> : <ChevronRight size={12} />}
        <span style={{ flex: 1 }}>{title}</span>
        <span onClick={(e) => e.stopPropagation()} style={{ display: "inline-flex" }}>{extra}</span>
      </div>
      {open[id] && <div style={{ flex: grow ? 1 : undefined, minHeight: 0, overflowY: "auto", display: "flex", flexDirection: "column" }}>{body}</div>}
    </div>
  );

  return (
    <div style={{ display: "flex", flexDirection: "column", flex: 1, minHeight: 0 }}>
      <PanelHeader title={t("sidebar.tabs.inspector")} subtitle={subtitle} />
      {keys.length === 0 ? (
        <EmptyNote>{t("inspector.connectHub")}</EmptyNote>
      ) : (
        <>
          <div style={{ display: "flex", alignItems: "center", gap: 4, padding: "4px 8px 6px" }}>
            <Select grow value={key ?? ""} onChange={(v) => setPin(v === activeKey ? null : v)} title={t("inspector.deviceToInspect")}>
              {keys.map((k, i) => <option key={k} value={k}>{labels[i]}{k === activeKey ? t("inspector.activeSuffix") : ""}</option>)}
            </Select>
            <IconButton
              title={pin ? t("inspector.unpin") : t("inspector.pin")}
              onClick={() => setPin(pin ? null : key)}
              disabled={!key}
            >
              {pin ? <PinOff size={13} /> : <Pin size={13} />}
            </IconButton>
          </div>
          {section("live", t("inspector.live"), (
            <button
              type="button"
              onClick={() => updateSettings({ liveMode: !liveMode })}
              title={t("inspector.liveModeTitle")}
              style={{
                display: "inline-flex", alignItems: "center", gap: 3, fontSize: 10, fontWeight: 600, padding: "1px 5px",
                borderRadius: 4, cursor: "pointer", textTransform: "none",
                background: liveMode ? (p.dark ? "#3c2a05" : "#fde68a") : "transparent",
                color: liveMode ? (p.dark ? "#fcd34d" : "#78350f") : p.dimText,
                border: `1px solid ${liveMode ? (p.dark ? "#92400e" : "#f59e0b") : p.border}`,
              }}
            >
              <Zap size={10} /> {t("inspector.liveMode")}
            </button>
          ), <DevicePanel deviceKey={active ? key : null} />, false)}
          {section("files", t("inspector.files"), null, <DeviceFilesPanel deviceKey={key} active={active && open.files} />, true)}
        </>
      )}
    </div>
  );
}
