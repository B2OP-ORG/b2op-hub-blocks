import { KIND_LABEL, isAttrName, joystickNames, nameProblem, roleOf, widgetSymbols, type RemoteSymbol, type ValueType, type Widget } from "../../remote/layout";
import { CheckField } from "../components/CheckField";
import { ColorField } from "../components/ColorField";
import { FieldRow } from "../components/Field";
import { NumberField } from "../components/NumberField";
import { CodeUsage, DeleteButton, PropertyNote, PropertyPanel } from "../components/PropertyPanel";
import { PropertyGroup } from "../components/PropertyGroup";
import { SelectField } from "../components/SelectField";
import { TextField } from "../components/TextField";
import type { FoldState } from "../hooks/useFoldState";
import { MIN_H, MIN_W } from "./bounds";
import { normAngle } from "../../geometry/rotation";
import { t } from "../../i18n";

/** Inspector for the selected remote widget (same grouped layout as the scene editor's). */
export function RemoteProperties({ w, fileName, others, folds, onChange, onDelete }: {
  w: Widget;
  fileName: string;
  /** Symbols of the other widgets with the same role (whole project). */
  others: RemoteSymbol[];
  /** Folded groups (remembered per user). */
  folds: FoldState;
  onChange: (patch: Partial<Widget>) => void;
  onDelete: () => void;
}) {
  const role = roleOf(w.kind);
  const otherNames = new Set(others.map((s) => s.name));
  const otherIds = new Set(others.map((s) => s.id));
  const names = w.kind === "joystick" ? joystickNames(w.name) : [w.name];
  // Controls and indicators share names and ids (one id space on the hub).
  const nameErr = nameProblem(w.name, w.kind) ?? (names.some((n) => otherNames.has(n)) ? t("remote.nameConflict") : null);
  const ids = w.kind === "joystick" ? [w.id, w.idY ?? w.id + 1] : [w.id];
  const idErr = ids.some((i) => otherIds.has(i)) ? t("remote.idConflict") : w.kind === "joystick" && ids[0] === ids[1] ? t("remote.joystickIds") : null;
  const sym = widgetSymbols(w, fileName)[0];
  const typeConst = sym ? ["remote.INT", "remote.FLOAT", "remote.BOOL", "remote.STR"][sym.type] : "";
  const usage = role === "control"
    ? [
        ...names.map((n) => (isAttrName(n) ? `remote.${n}` : `remote.get("${n}")`)),
        ...ids.map((i) => `remote.send(${i}, value)  # set it`),
      ].join("\n")
    : `remote.create_message(${w.id}, "${w.name}", ${typeConst})\nremote.send(${w.id}, value)`;
  const isInt = w.valueType === "int";
  const group = (id: string, title: string, children: React.ReactNode) => (
    <PropertyGroup title={title} folded={folds.isFolded(id)} onToggle={() => folds.toggle(id)}>{children}</PropertyGroup>
  );

  return (
    <PropertyPanel title={KIND_LABEL[w.kind]} subtitle={role}>
      {group("general", t("props.general"), <>
        <TextField label={w.kind === "joystick" ? t("remote.nameJoystick") : t("devices.info.name")} value={w.name} error={nameErr} onCommit={(v) => onChange({ name: v.trim() })} />
        <FieldRow>
          <NumberField label={w.kind === "joystick" ? t("remote.xId") : t("remote.id")} value={w.id} min={0} max={255} int onCommit={(v) => onChange({ id: v })} />
          {w.kind === "joystick" && <NumberField label={t("remote.yId")} value={w.idY ?? w.id + 1} min={0} max={255} int onCommit={(v) => onChange({ idY: v })} />}
        </FieldRow>
        {idErr && <PropertyNote>{idErr}</PropertyNote>}
      </>)}

      {group("layout", t("props.layout"), <>
        <FieldRow>
          <NumberField label="X" value={w.x} int onCommit={(x) => onChange({ x })} />
          <NumberField label="Y" value={w.y} int onCommit={(y) => onChange({ y })} />
        </FieldRow>
        <FieldRow>
          <NumberField label={t("props.width")} value={w.w} min={MIN_W} int onCommit={(v) => onChange({ w: v })} />
          <NumberField label={t("props.height")} value={w.h} min={MIN_H} int onCommit={(v) => onChange({ h: v })} />
        </FieldRow>
        <NumberField label={t("props.rotation")} value={w.angle ?? 0} min={-360} max={360} int onCommit={(v) => onChange({ angle: normAngle(v) || undefined })} />
      </>)}

      {group("value", t("props.value"), <>
        {(w.kind === "slider" || w.kind === "gauge") && (
          <SelectField grow label={t("props.chartType")} value={w.valueType ?? "int"} options={[["int", t("remote.typeInt")], ["float", t("remote.typeFloat")]]} onChange={(v) => onChange({ valueType: v as ValueType })} />
        )}
        {w.kind === "display" && (
          <SelectField grow label={t("props.chartType")} value={w.valueType ?? "float"} options={[["int", "int"], ["float", "float"], ["bool", "bool"], ["str", t("remote.typeStr")]]} onChange={(v) => onChange({ valueType: v as ValueType })} />
        )}
        {(w.kind === "slider" || w.kind === "gauge") && (
          <FieldRow>
            <NumberField label={t("props.min")} value={w.min ?? 0} int={isInt} onCommit={(v) => onChange({ min: v })} />
            <NumberField label={t("props.max")} value={w.max ?? 100} int={isInt} onCommit={(v) => onChange({ max: v })} />
          </FieldRow>
        )}
        {w.kind === "slider" && (
          <>
            <FieldRow>
              <NumberField label={t("remote.step")} value={w.step ?? 1} min={0} int={isInt} onCommit={(v) => onChange({ step: v || (isInt ? 1 : 0.1) })} />
              <NumberField label={t("remote.start")} value={w.initial ?? 0} int={isInt} onCommit={(v) => onChange({ initial: v })} />
            </FieldRow>
            <CheckField label={t("remote.springBack")} value={!!w.springBack} onChange={(v) => onChange({ springBack: v })} />
          </>
        )}
        {w.kind === "joystick" && <NumberField label={t("remote.range")} value={w.max ?? 100} min={1} int onCommit={(v) => onChange({ max: v })} />}
      </>)}

      {group("appearance", t("props.appearance"), <>
        {w.kind === "gauge" && (
          <SelectField grow label={t("remote.style")} value={w.style ?? "bar"} options={[["bar", t("scene.kinds.bar")], ["dial", t("remote.dial")]]} onChange={(v) => onChange({ style: v as "bar" | "dial" })} />
        )}
        {w.kind === "led" && <ColorField label={t("remote.colour")} value={w.color ?? "#22c55e"} required onChange={(v) => onChange({ color: v })} />}
      </>)}

      <CodeUsage code={usage} />
      <DeleteButton onClick={onDelete} />
    </PropertyPanel>
  );
}
