import { useApp } from "../../state/store";
import { usePalette } from "../theme";
import type { LiveSectionId } from "../../device/boards";
import { BatterySection } from "./BatterySection";
import { ButtonsSection } from "./ButtonsSection";
import { OrientationSection } from "./OrientationSection";
import { PortsSection } from "./PortsSection";
import { useDevicePolling } from "./useDevicePolling";

/** Live readings of one device (the sections its live facet fills); needs live mode. */
export function DevicePanel({ deviceKey }: { deviceKey: string | null }) {
  const d = useApp((s) => (deviceKey ? s.devices[deviceKey] : undefined));
  const liveMode = useApp((s) => s.project.settings.liveMode);
  const updateSettings = useApp((s) => s.updateSettings);
  const p = usePalette();
  useDevicePolling(d ? d.key : null, liveMode);

  const section = (id: LiveSectionId) => {
    if (!d) return null;
    switch (id) {
      case "battery": return <BatterySection key={id} live={d.live} />;
      case "buttons": return <ButtonsSection key={id} live={d.live} profile={d.handle.profile} />;
      case "orientation": return <OrientationSection key={id} live={d.live} />;
      case "ports": return <PortsSection key={id} live={d.live} profile={d.handle.profile} />;
    }
  };

  return (
    <div style={{
      fontFamily: "ui-monospace, SFMono-Regular, Menlo, monospace",
      fontSize: 12,
      width: "100%",
      background: p.dark ? "#071018" : p.panelBg,
      color: p.text, display: "flex", flexDirection: "column", minHeight: 0,
    }}>
      {!d && <div style={{ padding: 12, color: p.dimText }}>No device selected.</div>}

      {d && !d.handle.live && <div style={{ padding: 12, color: p.dimText }}>This device has no live data.</div>}

      {d?.handle.live && !liveMode && (
        <div style={{ padding: 12, color: p.dimText, lineHeight: 1.5 }}>
          Live device data needs live mode.{" "}
          <button
            type="button"
            onClick={() => updateSettings({ liveMode: true })}
            style={{ background: p.accent, color: "#fff", border: "none", borderRadius: 4, padding: "2px 8px", cursor: "pointer", fontWeight: 600 }}
          >
            Enable live mode
          </button>
        </div>
      )}

      {d?.handle.live && liveMode && <div>{d.handle.live.sections.map(section)}</div>}
    </div>
  );
}
