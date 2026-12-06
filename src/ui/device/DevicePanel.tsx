import { useApp } from "../../state/store";
import { usePalette } from "../theme";
import type { LiveSectionId } from "../../device/boards";
import { BatterySection } from "./BatterySection";
import { ButtonsSection } from "./ButtonsSection";
import { OrientationSection } from "./OrientationSection";
import { PortsSection } from "./PortsSection";
import { useLiveSubscription } from "./useLiveSubscription";
import { t } from "../../i18n";

/**
 * Live readings of one device (the sections its live facet fills). Mounted =
 * subscribed: the hub streams its state while this is shown.
 */
export function DevicePanel({ deviceKey }: { deviceKey: string | null }) {
  const d = useApp((s) => (deviceKey ? s.devices[deviceKey] : undefined));
  const p = usePalette();
  useLiveSubscription(d ? d.key : null);

  const section = (id: LiveSectionId) => {
    if (!d) return null;
    switch (id) {
      case "battery": return <BatterySection key={id} live={d.live} />;
      case "buttons": return <ButtonsSection key={id} live={d.live} profile={d.handle.profile} />;
      case "orientation": return <OrientationSection key={id} live={d.live} />;
      case "ports": return <PortsSection key={id} live={d.live} profile={d.handle.profile} />;
    }
  };

  const sections = d?.handle.live?.sections ?? [];
  return (
    <div style={{
      fontFamily: "ui-monospace, SFMono-Regular, Menlo, monospace",
      fontSize: 12,
      width: "100%",
      background: p.dark ? "#071018" : p.panelBg,
      color: p.text, display: "flex", flexDirection: "column", minHeight: 0,
    }}>
      {!d && <div style={{ padding: 12, color: p.dimText }}>{t("device.noneSelected")}</div>}

      {d && sections.length === 0 && <div style={{ padding: 12, color: p.dimText }}>{t("device.noLiveData")}</div>}

      {sections.length > 0 && <div>{sections.map(section)}</div>}
    </div>
  );
}
