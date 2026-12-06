import type { LiveState } from "../../state/store";
import type { BoardProfile } from "../../device/boards";
import { usePalette } from "../theme";
import { deviceColors, deviceName, portColor } from "./deviceInfo";
import { PanelSection } from "./PanelSection";
import { t } from "../../i18n";

/** Each port: attached device and its current value(s). */
export function PortsSection({ live, profile }: { live: LiveState; profile: BoardProfile | null }) {
  const c = deviceColors(usePalette());
  const { sensorValues, sensorModes, portTypes: deviceType } = live;
  const ports = profile?.ports ?? [];
  return (
    <PanelSection title={t("device.ports")} titleGap={8} last>
      {ports.map(({ name }) => {
        const vals = sensorValues[name];
        const type = deviceType[name];
        const connected = type !== undefined && type !== 0;
        return (
          <div key={name} style={{ display: "flex", justifyContent: "space-between", marginBottom: 4, alignItems: "baseline" }}>
            <span style={{ color: c.heading, minWidth: 38, fontWeight: 600 }}>{name}</span>
            <span style={{ color: portColor(type ?? 0), flex: 1, marginLeft: 6, fontSize: 11 }}>{connected ? deviceName(type) : "(—)"}</span>
            <span style={{ color: c.value, textAlign: "right", fontSize: 11 }}>
              {vals && vals.length > 0 && sensorModes[name] !== undefined && (
                <span style={{ opacity: 0.6, marginRight: 4 }} title={t("device.portMode")}>m{sensorModes[name]}</span>
              )}
              {vals && vals.length > 0
                ? vals.length === 1
                  ? vals[0].toFixed(1)
                  : `[${vals.map((v) => v.toFixed(1)).join(", ")}]`
                : ""}
            </span>
          </div>
        );
      })}
    </PanelSection>
  );
}
