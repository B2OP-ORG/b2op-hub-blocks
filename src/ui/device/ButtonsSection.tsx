import type { LiveState } from "../../state/store";
import type { BoardProfile } from "../../device/boards";
import { PanelSection } from "./PanelSection";
import { t } from "../../i18n";

const DPAD = ["up", "left", "center", "right", "down"];

/** The board's buttons, lit while pressed: a d-pad for the hub's five, else a row. */
export function ButtonsSection({ live, profile }: { live: LiveState; profile: BoardProfile | null }) {
  const names = profile?.buttons ?? [];
  const btn = (label: string) => <Btn label={label} pressed={!!live.buttons[label]} />;
  const dpad = names.length === DPAD.length && DPAD.every((b) => names.includes(b));
  return (
    <PanelSection title={t("device.buttons")} titleGap={8}>
      <div style={{ display: "flex", justifyContent: "center" }}>
        {dpad ? (
          <div style={{ display: "grid", gridTemplateColumns: "1fr 1fr 1fr", gap: 4, width: 120 }}>
            <div />{btn("up")}<div />
            {btn("left")}{btn("center")}{btn("right")}
            <div />{btn("down")}<div />
          </div>
        ) : (
          <div style={{ display: "flex", flexWrap: "wrap", gap: 8 }}>{names.map((n) => <span key={n}>{btn(n)}</span>)}</div>
        )}
      </div>
    </PanelSection>
  );
}

function Btn({ label, pressed }: { label: string; pressed: boolean }) {
  return (
    <div style={{
      display: "flex", flexDirection: "column", alignItems: "center", gap: 2,
      cursor: "default", userSelect: "none",
    }}>
      <div style={{
        width: 18, height: 18, borderRadius: "50%",
        background: pressed ? "#4cc3ff" : "#1a3540",
        boxShadow: pressed ? "0 0 8px #4cc3ff80" : "none",
        border: `1px solid ${pressed ? "#4cc3ff" : "#2a5060"}`,
        transition: "background 0.1s, box-shadow 0.1s",
      }} />
      <span style={{ fontSize: 9, color: pressed ? "#dff5fb" : "#3a5a64", letterSpacing: 0.5 }}>
        {label}
      </span>
    </div>
  );
}
