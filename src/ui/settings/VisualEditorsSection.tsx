import { useState } from "react";
import { useTranslation } from "react-i18next";
import { ChevronLeft, ChevronRight, Columns2, Rows2 } from "lucide-react";
import { useApp } from "../../state/store";
import {
  DEFAULT_PANEL_LAYOUT, PANEL_TOOL_LABEL, flattenLayout, moveTool, parsePanelLayout, serializePanelLayout, toggleStacked,
  type LayoutItem, type PanelLayout, type PanelTool,
} from "../../settings/panelLayout";
import { usePalette } from "../theme";
import { IconButton } from "../components/IconButton";
import { DEFAULT_ROTATE_SNAP } from "../../settings/editorSettings";
import { GroupTitle, Note, NumberInput, Row } from "./settingsFields";


/** Settings › Scene & remote: where the outline, properties and palette sit around the canvas; rotate handle snapping. */
export function VisualEditorsSection() {
  const p = usePalette();
  const { t } = useTranslation();
  const label = (i: LayoutItem) => (i === "canvas" ? t("settings.visual.canvas") : t(PANEL_TOOL_LABEL[i]));
  const layoutStr = useApp((s) => s.editorSettings.panelLayout);
  const update = useApp((s) => s.updateEditorSettings);
  const snap = useApp((s) => s.editorSettings.rotateSnap);
  // Remounts the number inputs on "Reset to defaults" (they keep their own text while typing).
  const [snapGen, setSnapGen] = useState(0);
  const layout = parsePanelLayout(layoutStr);
  const flat = flattenLayout(layout);
  const set = (l: PanelLayout) => update({ panelLayout: serializePanelLayout(l) });

  const box: React.CSSProperties = {
    display: "flex", alignItems: "center", gap: 2, padding: "4px 4px 4px 8px", borderRadius: 6,
    border: `1px solid ${p.border}`, background: p.panelBg, fontSize: 12, whiteSpace: "nowrap",
  };

  return (
    <>
      <GroupTitle onReset={() => update({ panelLayout: DEFAULT_PANEL_LAYOUT })}>{t("settings.visual.panelLayout")}</GroupTitle>
      <Note>{t("settings.visual.panelLayoutNote")}</Note>

      {/* Editor: items in screen order, join toggles between neighbouring tools */}
      <div style={{ display: "flex", alignItems: "center", gap: 6, flexWrap: "wrap", padding: "8px 0" }}>
        {flat.map((f, i) => {
          const prev = flat[i - 1];
          const joiner = i > 0 && f.item !== "canvas" && prev.item !== "canvas";
          return (
            <div key={f.item} style={{ display: "contents" }}>
              {joiner && (
                <IconButton variant="subtle" onClick={() => set(toggleStacked(layout, i))}
                  title={t(f.stacked ? "settings.visual.stackedTitle" : "settings.visual.splitTitle", { a: label(prev.item), b: label(f.item) })}
                  style={{ border: `1px solid ${p.border}`, color: f.stacked ? p.accent : p.dimText }}>
                  {f.stacked ? <Rows2 size={14} /> : <Columns2 size={14} />}
                </IconButton>
              )}
              {f.item === "canvas" ? (
                <div style={{ ...box, padding: "4px 16px", borderStyle: "dashed", color: p.dimText }}>{t("settings.visual.canvas")}</div>
              ) : (
                <div style={box}>
                  {label(f.item)}
                  <IconButton variant="subtle" title={t("settings.visual.moveLeft", { tool: label(f.item) })} disabled={i === 0} onClick={() => set(moveTool(layout, f.item as PanelTool, -1))}><ChevronLeft size={14} /></IconButton>
                  <IconButton variant="subtle" title={t("settings.visual.moveRight", { tool: label(f.item) })} disabled={i === flat.length - 1} onClick={() => set(moveTool(layout, f.item as PanelTool, 1))}><ChevronRight size={14} /></IconButton>
                </div>
              )}
            </div>
          );
        })}
      </div>

      {/* Preview of the resulting layout */}
      <div style={{ display: "flex", gap: 4, height: 110, maxWidth: 420, padding: 4, borderRadius: 6, border: `1px solid ${p.border}`, background: p.panelAltBg }}>
        {layout.map((col) => (
          <div key={col.join("-")} style={{ flex: col[0] === "canvas" ? 2.5 : 1, minWidth: 0, display: "flex", flexDirection: "column", gap: 4 }}>
            {col.map((item) => (
              <div key={item} style={{
                flex: 1, display: "flex", alignItems: "center", justifyContent: "center", borderRadius: 4, fontSize: 11, overflow: "hidden",
                border: `1px ${item === "canvas" ? "dashed" : "solid"} ${p.border}`,
                background: item === "canvas" ? "transparent" : p.panelBg, color: item === "canvas" ? p.dimText : p.text,
              }}>
                {label(item)}
              </div>
            ))}
          </div>
        ))}
      </div>
      <div style={{ fontSize: 11, color: p.dimText, marginTop: 6 }}>
        <code>{layoutStr}</code>
      </div>

      <GroupTitle onReset={() => { update({ rotateSnap: DEFAULT_ROTATE_SNAP }); setSnapGen((g) => g + 1); }}>{t("settings.visual.rotating")}</GroupTitle>
      <Note>{t("settings.visual.rotatingNote")}</Note>
      <Row label={t("settings.visual.stepNear")}>
        <NumberInput key={`n${snapGen}`} value={snap.near} min={1} max={90} onChange={(near) => update({ rotateSnap: { ...snap, near } })} suffix={t("settings.units.degrees")} />
      </Row>
      <Row label={t("settings.visual.stepFar")}>
        <NumberInput key={`f${snapGen}`} value={snap.far} min={1} max={90} onChange={(far) => update({ rotateSnap: { ...snap, far } })} suffix={t("settings.units.degrees")} />
      </Row>
      <Row label={t("settings.visual.switchDistance")} help={t("settings.visual.switchDistanceHelp")}>
        <NumberInput key={`d${snapGen}`} value={snap.distance} min={0} max={1000} onChange={(distance) => update({ rotateSnap: { ...snap, distance } })} suffix={t("settings.units.px")} />
      </Row>
    </>
  );
}
