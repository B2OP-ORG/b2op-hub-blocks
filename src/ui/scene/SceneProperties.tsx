import { EVENT_KINDS, type SceneDoc } from "../../scene/model";
import { usePalette } from "../theme";
import { CodeUsage, PropertyPanel } from "../components/PropertyPanel";
import { ColorField } from "../components/ColorField";
import { Trans } from "react-i18next";
import { t } from "../../i18n";

/** Inspector when nothing is selected: scene-wide settings and how to use it. */
export function SceneProperties({ doc, module, onChange }: { doc: SceneDoc; module: string; onChange: (patch: Partial<SceneDoc>) => void }) {
  const p = usePalette();
  const events = doc.widgets.filter((w) => EVENT_KINDS.includes(w.kind));
  const nested = module.includes(".");
  return (
    <PropertyPanel title={t("sceneEditor.scene")} subtitle={module}>
      <ColorField label={t("sceneEditor.background")} value={doc.bg} onChange={(v) => onChange({ bg: v ?? "#000000" })} required />
      <CodeUsage code={[`import ${module}`, `${module}.show()`, ...(events[0] ? [`${module}.on("${events[0].name}", my_function)`] : [])].join("\n")} />
      {nested && <div style={{ color: p.warnText, fontSize: 12 }}><Trans i18nKey="sceneEditor.nestedWarning" values={{ module }} /></div>}
      <div style={{ fontSize: 12, color: p.dimText, lineHeight: 1.5 }}>
        <Trans i18nKey="sceneEditor.timerNote" />
      </div>
    </PropertyPanel>
  );
}
