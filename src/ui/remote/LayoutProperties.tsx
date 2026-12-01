import { isAttrName, roleOf, type RemoteLayout } from "../../remote/layout";
import { useApp } from "../../state/store";
import { usePalette } from "../theme";
import { CodeUsage, PropertyPanel } from "../components/PropertyPanel";
import { CheckField } from "../components/CheckField";

/** Inspector when nothing is selected: the controller as a whole and how to use it. */
export function LayoutProperties({ layout, fileName, conflicts, onRolesChange }: {
  layout: RemoteLayout;
  fileName: string;
  /** Widgets whose name or id clashes with another one of the project. */
  conflicts: number;
  /** Bind the controller to project roles ([] = every device). */
  onRolesChange: (roles: string[]) => void;
}) {
  const p = usePalette();
  const targets = useApp((s) => s.mfp.targets);
  const roles = (layout.roles ?? []).filter((r) => targets.some((t) => t.id === r));
  const toggleRole = (id: string, on: boolean) => onRolesChange(on ? [...roles, id] : roles.filter((r) => r !== id));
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
  const plural = (n: number, word: string) => `${n} ${word}${n === 1 ? "" : "s"}`;
  return (
    <PropertyPanel title="Controller" subtitle={fileName}>
      <div style={{ fontSize: 12, color: p.text }}>{plural(controls.length, "control")} · {plural(indicators.length, "indicator")}</div>
      {conflicts > 0 && (
        <div style={{ color: p.danger, fontSize: 12 }}>
          {conflicts === 1 ? "1 widget has" : `${conflicts} widgets have`} a name or id used elsewhere in the project (red outline).
        </div>
      )}
      {targets.length > 0 && (
        <div style={{ display: "flex", flexDirection: "column", gap: 2 }}>
          <div style={{ fontSize: 12, fontWeight: 600, color: p.text }}>Used by</div>
          <CheckField label="Every hub" value={roles.length === 0} onChange={(v) => { if (v) onRolesChange([]); }} />
          {targets.map((t) => (
            <CheckField key={t.id} label={`${t.role} (${t.entry})`} value={roles.includes(t.id)} onChange={(v) => toggleRole(t.id, v)} />
          ))}
        </div>
      )}
      <CodeUsage code={code} />
      <div style={{ fontSize: 12, color: p.dimText, lineHeight: 1.5 }}>
        Select a widget to edit its properties. Drag one onto the bin, or back onto the toolbox, to delete it.
        Run a program to use the controller, or try it in Preview.
      </div>
    </PropertyPanel>
  );
}
