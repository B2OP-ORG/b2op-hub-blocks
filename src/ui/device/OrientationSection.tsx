import type { LiveState } from "../../state/store";
import { PanelSection } from "./PanelSection";
import { t } from "../../i18n";

/** Pitch / yaw / roll in degrees (bold past ±45°). */
export function OrientationSection({ live }: { live: LiveState }) {
  const { orientation } = live;
  return (
    <PanelSection title={t("device.orientation")}>
      <div style={{ display: "flex", justifyContent: "space-between" }}>
        <AxisVal label={t("device.pitchShort")} value={orientation.pitch} color="#f97316" />
        <AxisVal label={t("device.yawShort")} value={orientation.yaw}   color="#a855f7" />
        <AxisVal label={t("device.rollShort")} value={orientation.roll}  color="#22c55e" />
      </div>
    </PanelSection>
  );
}

function AxisVal({ label, value, color }: { label: string; value: number; color: string }) {
  const bold = Math.abs(value) > 45;
  return (
    <div style={{ display: "flex", flexDirection: "column", alignItems: "center", gap: 2 }}>
      <span style={{ color, fontSize: 10, fontWeight: 700 }}>{label}</span>
      <span style={{ color, fontWeight: bold ? 700 : 400, fontSize: 13 }}>{value.toFixed(1)}°</span>
    </div>
  );
}
