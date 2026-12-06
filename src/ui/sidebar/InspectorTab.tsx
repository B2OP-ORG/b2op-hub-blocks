import { useState } from "react";
import { ChevronDown, ChevronRight, Pin, PinOff } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, useApp } from "../../state/store";
import { usePalette } from "../theme";
import { PanelHeader } from "../components/PanelHeader";
import { IconButton } from "../components/IconButton";
import { EmptyNote } from "../components/EmptyNote";
import { Select } from "../components/Select";
import { DevicePanel } from "../device/DevicePanel";
import { DeviceFilesPanel } from "./DeviceFilesPanel";
import { SplitPane } from "../components/SplitPane";
import { t } from "../../i18n";

interface SectionsOpen { live: boolean; files: boolean }
const OPEN_KEY = "b2op.inspector.open";

function loadOpen(): SectionsOpen {
  try {
    const v = JSON.parse(localStorage.getItem(OPEN_KEY) ?? "null") as Partial<SectionsOpen> | null;
    if (v && typeof v === "object") return { live: v.live !== false, files: v.files !== false };
  } catch { /* storage unavailable / bad value */ }
  return { live: true, files: true };
}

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
  const setPin = useApp((s) => s.setInspectorPin);
  const [open, setOpenState] = useState(loadOpen);
  const setOpen = (f: (o: SectionsOpen) => SectionsOpen) => setOpenState((o) => {
    const next = f(o);
    try { localStorage.setItem(OPEN_KEY, JSON.stringify(next)); } catch { /* not remembered */ }
    return next;
  });

  const subtitle = d ? `${d.handle.identity.model.name}${d.handle.identity.model.version ? ` ${d.handle.identity.model.version}` : ""} · fw ${d.handle.identity.model.fw}` : undefined;

  // An open section fills its share of the height (scrolling inside); a closed
  // one is just its header.
  const section = (id: keyof SectionsOpen, title: string, extra: React.ReactNode, body: React.ReactNode) => (
    <div style={{ display: "flex", flexDirection: "column", minHeight: 0, flex: open[id] ? 1 : "0 0 auto", borderTop: `1px solid ${p.border}` }}>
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
      {open[id] && <div style={{ flex: 1, minHeight: 0, overflowY: "auto", display: "flex", flexDirection: "column" }}>{body}</div>}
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
          {(() => {
            // The live panel is only mounted while its section is open and the
            // tab shown: that is when the hub streams its state.
            const live = section("live", t("inspector.live"), null, <DevicePanel deviceKey={active ? key : null} />);
            const files = section("files", t("inspector.files"), null, <DeviceFilesPanel deviceKey={key} active={active && open.files} />);
            // Both open: a draggable split between them (remembered).
            return open.live && open.files
              ? <SplitPane storageKey="b2op.inspector.split" defaultRatio={0.45} top={live} bottom={files} />
              : <>{live}{files}<div style={{ flex: open.live || open.files ? 0 : 1 }} /></>;
          })()}
        </>
      )}
    </div>
  );
}
