import { isAttrName, roleOf, type RemoteLayout } from "../../remote/layout";
import { useShallow } from "zustand/react/shallow";
import { useApp } from "../../state/store";
import { hubName, runnableEntries } from "../actions/hubs";
import { usePalette } from "../theme";
import { CodeUsage, PropertyPanel } from "../components/PropertyPanel";
import { CheckField } from "../components/CheckField";
import { t } from "../../i18n";

/** Inspector when nothing is selected: the controller as a whole and how to use it. */
export function LayoutProperties({ layout, fileName, conflicts, onFilesChange }: {
  layout: RemoteLayout;
  fileName: string;
  /** Widgets whose name or id clashes with another one of the project. */
  conflicts: number;
  /** Bind the controller to hubs running these files ([] = every hub). */
  onFilesChange: (files: string[]) => void;
}) {
  const p = usePalette();
  // Offered once the project binds hubs: every runnable file, with the hubs running it.
  const bound = useApp((s) => s.mfp.hubs.length > 0);
  const entries = useApp(useShallow((s) => runnableEntries(s.mfp)));
  const hubsOf = useApp(useShallow((s) => entries.map((e) => s.mfp.hubs.filter((h) => h.entry === e).map((h) => hubName(h.chipId)).join(", "))));
  const chosen = layout.files ?? [];
  const toggleFile = (f: string, on: boolean) => onFilesChange(on ? [...chosen, f] : chosen.filter((x) => x !== f));
  const controls = layout.widgets.filter((w) => roleOf(w.kind) === "control");
  const indicators = layout.widgets.filter((w) => roleOf(w.kind) === "indicator");
  const c = controls.find((w) => w.kind !== "joystick") ?? controls[0];
  const ind = indicators[0];
  const read = c ? (c.kind === "joystick" ? `${c.name}_x` : c.name) : "";
  const code = [
    "import remote",
    ...(c ? [`${isAttrName(read) ? `remote.${read}` : `remote.get("${read}")`}  # read a control`] : []),
    ...(ind ? [`remote.send(${ind.id}, value)  # update ${ind.name}`] : []),
  ].join("\n");
  return (
    <PropertyPanel title={t("remote.controller")} subtitle={fileName}>
      <div style={{ fontSize: 12, color: p.text }}>{t("remote.controlCount", { count: controls.length })} · {t("remote.indicatorCount", { count: indicators.length })}</div>
      {conflicts > 0 && (
        <div style={{ color: p.danger, fontSize: 12 }}>
          {t("remote.conflicts", { count: conflicts })}
        </div>
      )}
      {(bound || chosen.length > 0) && (
        <div style={{ display: "flex", flexDirection: "column", gap: 2 }}>
          <div style={{ fontSize: 12, fontWeight: 600, color: p.text }}>{t("remote.usedBy")}</div>
          <CheckField label={t("remote.everyHub")} value={chosen.length === 0} onChange={(v) => { if (v) onFilesChange([]); }} />
          {[...entries, ...chosen.filter((f) => !entries.includes(f))].map((f, i) => (
            <CheckField key={f} label={hubsOf[i] ? t("remote.hubsRunning", { file: f, hubs: hubsOf[i] }) : t("remote.hubsRunningFile", { file: f })}
              value={chosen.includes(f)} onChange={(v) => toggleFile(f, v)} />
          ))}
        </div>
      )}
      <CodeUsage code={code} />
      <div style={{ fontSize: 12, color: p.dimText, lineHeight: 1.5 }}>
        {t("remote.help")}
      </div>
    </PropertyPanel>
  );
}
