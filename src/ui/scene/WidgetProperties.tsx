import {
  ARC_MODES, CHECK_KINDS, chartPointCount, FONT_SIZES, ITEM_KINDS, KIND_LABEL, LONG_MODES, TEXT_KINDS, isContainer, nameProblem,
  type ArcMode, type FontSize, type LongMode, type SceneDoc, type SceneKind, type SceneWidget, type TextAlign,
} from "../../scene/model";
import { LV_ARC_WIDTH, sweepOf, clampedPos, drawnSize, effectiveCrop, isOutside, normalizeLine, rotateLine, widgetAngle } from "../../scene/geometry";
import { normAngle } from "../../geometry/rotation";
import { usePalette } from "../theme";
import { Button } from "../components/Button";
import { CheckField } from "../components/CheckField";
import { ColorField } from "../components/ColorField";
import { FieldRow } from "../components/Field";
import { NumberField } from "../components/NumberField";
import { CodeUsage, DeleteButton, PropertyPanel } from "../components/PropertyPanel";
import { PropertyGroup } from "../components/PropertyGroup";
import panelStyles from "../components/PropertyPanel.module.css";
import { SelectField } from "../components/SelectField";
import { TextAreaField } from "../components/TextAreaField";
import { TextField } from "../components/TextField";
import type { FoldState } from "../hooks/useFoldState";
import { AngleDial } from "./AngleDial";
import { ARC_PRESETS } from "./constants";
import { ImageField } from "./ImageField";
import { ItemsField } from "./ItemsField";
import { usageFor } from "./usage";
import { t as tr } from "../../i18n";

/** Inspector for the selected scene widget. */
export function WidgetProperties({ doc, w, module, scenePath, selPath, folds, onChange, onDelete }: {
  doc: SceneDoc;
  w: SceneWidget;
  module: string;
  /** Project path of the scene file (images are resolved next to it). */
  scenePath: string;
  /** The selection and everything inside it (can't become its own parent). */
  selPath: Set<string>;
  folds: FoldState;
  onChange: (patch: Partial<SceneWidget>) => void;
  onDelete: () => void;
}) {
  const p = usePalette();
  const k = w.kind;
  const containers = doc.widgets.filter((o) => isContainer(o.kind) && !selPath.has(o.uid));
  const parent = doc.widgets.find((o) => o.uid === w.parent);
  const has = (...kinds: SceneKind[]) => kinds.includes(k);
  const colorLabel = has("line", "arcline") ? tr("props.lineColour") : has("led") ? tr("props.ledColour") : has("qrcode") ? tr("props.darkColour") : has("bar", "slider", "arc", "spinner", "chart") ? tr("props.indicatorColour")
    : has("roller") ? tr("props.selectionColour") : has("switch") ? tr("props.onColour") : has("tabview") ? tr("props.activeTabColour") : tr("props.textColour");
  const bgLabel = has("qrcode") ? tr("props.lightColour") : has("arc", "spinner") ? tr("props.trackColour") : has("rect", "ellipse") ? tr("props.fill") : tr("sceneEditor.background");
  const textish = has("label", "button", "checkbox", "textarea", "list", "roller", "dropdown", "table", "tabview", "panel", "scrollbox", "scale", "arc");
  const lockAspect = k === "image" && w.keepAspect !== false && w.w > 0 && w.h > 0;
  const boxed = !has("line", "led", "spinner", "qrcode", "arc", "arcline", "scale", "switch", "checkbox");
  const group = (id: string, title: string, children: React.ReactNode) => (
    <PropertyGroup title={title} folded={folds.isFolded(id)} onToggle={() => folds.toggle(id)}>{children}</PropertyGroup>
  );
  const num = (label: string, value: number, patch: (v: number) => Partial<SceneWidget>, min?: number, max?: number) => (
    <NumberField label={label} value={value} min={min} max={max} int onCommit={(v) => onChange(patch(v))} />
  );

  return (
    <PropertyPanel title={KIND_LABEL[k]}>
      {group("general", tr("props.general"), <>
        <TextField label={tr("props.name")} value={w.name} validate={(v) => nameProblem(v.trim(), doc, w.uid, k)} onCommit={(v) => onChange({ name: v.trim() })} />
        <SelectField grow label={tr("props.inside")} value={w.parent ?? ""} options={[["", tr("props.screen")], ...containers.map((c): [string, string] => [c.uid, `${c.name} (${KIND_LABEL[c.kind]})`])]}
          onChange={(v) => onChange({ parent: v || undefined, tab: doc.widgets.find((o) => o.uid === v)?.kind === "tabview" ? 0 : undefined, x: 0, y: 0 })} />
        {parent?.kind === "tabview" && (
          <SelectField grow label={tr("props.tab")} value={String(w.tab ?? 0)} options={(parent.items ?? [tr("scene.defaults.tab")]).map((t, i): [string, string] => [String(i), t])} onChange={(v) => onChange({ tab: Number(v) })} />
        )}
        <CheckField label={tr("props.hidden")} value={!!w.hidden} onChange={(v) => onChange({ hidden: v || undefined })} />
      </>)}

      {group("layout", tr("props.layout"), <>
        <FieldRow>
          {num("X", w.x, (x) => ({ x }))}
          {num("Y", w.y, (y) => ({ y }))}
        </FieldRow>
        {k === "qrcode"
          ? num(tr("props.maxSize", { size: drawnSize(w).w }), Math.min(w.w, w.h), (v) => ({ w: v, h: v }), 8)
          : k !== "line" && (
            <FieldRow>
              {num(tr("props.width"), w.w, (v) => (lockAspect ? { w: v, h: Math.max(1, Math.round((v * w.h) / w.w)) } : { w: v }), 1)}
              {num(tr("props.height"), w.h, (v) => (lockAspect ? { h: v, w: Math.max(1, Math.round((v * w.w) / w.h)) } : { h: v }), 1)}
            </FieldRow>
          )}
        {k === "line"
          // Lines have no rotation of their own: this turns the points (around the middle of the line's box).
          ? <NumberField key={`rot-${JSON.stringify(w.points)}`} label={tr("props.rotateBy")} value={0} min={-360} max={360} int
              onCommit={(v) => onChange(rotateLine({ x: w.x, y: w.y, points: w.points }, v))} />
          : num(tr("props.rotation"), widgetAngle(w), (v) => ({ angle: normAngle(v) || undefined }), -360, 360)}
        {isOutside(doc, w) && (
          <div style={{ display: "flex", alignItems: "center", gap: 8, color: p.danger, fontSize: 12 }}>
            <span style={{ flex: 1 }}>{parent ? tr("props.outsideParent", { parent: parent.name }) : tr("props.outsideScreen")}</span>
            <Button onClick={() => onChange(clampedPos(doc, w))}>{tr("props.moveIntoView")}</Button>
          </div>
        )}
      </>)}

      {group("content", k === "image" ? tr("files.kinds.image") : tr("props.content"), <>
        {has(...TEXT_KINDS) && (has("label", "textarea")
          ? <TextAreaField label={tr("props.text")} value={w.text ?? ""} onCommit={(v) => onChange({ text: v })} />
          : <TextField label={k === "qrcode" ? tr("props.qrData") : tr("props.text")} value={w.text ?? ""} onCommit={(v) => onChange({ text: v })} />)}
        {k === "label" && (
          <SelectField grow label={tr("props.longText")} value={w.longMode ?? "wrap"} options={LONG_MODES.map((m): [string, string] => [m, tr(`props.longModes.${m}`)])}
            onChange={(v) => onChange({ longMode: v === "wrap" ? undefined : v as LongMode })} />
        )}
        {has(...ITEM_KINDS, "tabview") && (
          <ItemsField label={k === "tabview" ? tr("props.tabs") : tr("props.items")} items={w.items ?? []} icons={k === "list" ? w.icons ?? [] : undefined}
            onChange={(items, icons) => onChange({ items, ...(k === "list" ? { icons } : {}), value: Math.min(w.value ?? 0, Math.max(0, items.length - 1)) })} />
        )}
        {has("roller", "dropdown", "tabview") && (
          <SelectField grow label={k === "tabview" ? tr("props.activeTab") : tr("props.selected")} value={String(w.value ?? 0)}
            options={(w.items?.length ? w.items : [tr("scene.defaults.tab")]).map((t, i): [string, string] => [String(i), t])} onChange={(v) => onChange({ value: Number(v) })} />
        )}
        {k === "tabview" && num(tr("props.tabBarHeight"), w.barSize ?? 20, (barSize) => ({ barSize }), 8)}
        {k === "image" && <ImageField w={w} scenePath={scenePath} onChange={onChange} />}
        {k === "chart" && (
          <>
            <FieldRow>
              <SelectField grow label={tr("props.chartType")} value={w.chartType ?? "line"} options={[["line", tr("props.chartLine")], ["bar", tr("props.bars")]]} onChange={(v) => onChange({ chartType: v as "line" | "bar" })} />
              {num(w.chartType === "bar" ? tr("props.bars") : tr("props.pointsCount"), chartPointCount(w), (pointCount) => ({ pointCount }), 2, 1000)}
            </FieldRow>
            <TextField label={tr("props.startValues")} value={(w.values ?? []).join(", ")}
              onCommit={(v) => onChange({ values: v.split(/[,\s]+/).filter(Boolean).map(Number).filter(Number.isFinite).map(Math.round) })} />
          </>
        )}
        {k === "table" && (
          <TextAreaField label={tr("props.cells")} value={(w.cells ?? []).map((r) => r.join(" | ")).join("\n")}
            onCommit={(v) => onChange({ cells: v.split("\n").filter((l) => l.trim()).map((l) => l.split("|").map((c) => c.trim())) })} />
        )}
      </>)}

      {group("value", tr("props.value"), <>
        {has("bar", "slider", "arc", "scale", "chart") && (
          <FieldRow>
            {num(tr("props.min"), w.min ?? 0, (min) => ({ min }))}
            {num(tr("props.max"), w.max ?? 100, (max) => ({ max }))}
            {has("bar", "slider", "arc") && num(tr("props.value"), w.value ?? 0, (value) => ({ value }))}
          </FieldRow>
        )}
        {has("bar", "slider") && (
          <SelectField grow label={tr("props.fill")} value={w.barMode ?? "normal"} options={[["normal", tr("props.fromMin")], ["symmetrical", tr("props.fromZero")]]}
            onChange={(v) => onChange({ barMode: v === "normal" ? undefined : "symmetrical" })} />
        )}
        {k === "arc" && (
          <SelectField grow label={tr("props.fill")} value={w.arcMode ?? "normal"} options={ARC_MODES.map((m): [string, string] => [m, tr(`props.arcModes.${m}`)])}
            onChange={(v) => onChange({ arcMode: v === "normal" ? undefined : v as ArcMode })} />
        )}
        {has(...CHECK_KINDS) && <CheckField label={k === "led" ? tr("common.on") : tr("props.checked")} value={!!(k === "led" ? w.checked !== false : w.checked)} onChange={(v) => onChange({ checked: v })} />}
        {k === "scale" && (
          <FieldRow>
            {num(tr("props.ticks"), w.ticks ?? 11, (ticks) => ({ ticks }), 2)}
            {num(tr("props.numberEvery"), w.majorEvery ?? 5, (majorEvery) => ({ majorEvery }), 1)}
          </FieldRow>
        )}
      </>)}

      {has("arc", "arcline") && group("arc", tr("scene.kinds.arc"), <>
        {(() => {
          const start = w.startAngle ?? (k === "arc" ? 135 : 180), end = w.endAngle ?? (k === "arc" ? 45 : 0), rot = w.rotation ?? 0;
          const preset = rot === 0 ? ARC_PRESETS.find((q) => q.start === start && q.end === end)?.id ?? "custom" : "custom";
          const span = sweepOf(start, end);
          return (
            <>
              <SelectField grow label={tr("props.shape")} value={preset}
                options={[...ARC_PRESETS.map((q): [string, string] => [q.id, q.label]), ["custom", tr("props.customShape")]]}
                onChange={(id) => { const q = ARC_PRESETS.find((x) => x.id === id); if (q) onChange({ startAngle: q.start, endAngle: q.end, rotation: undefined }); }} />
              <AngleDial start={start} end={end} rotation={rot} onChange={onChange} />
              <FieldRow>
                {num(tr("props.start"), start, (startAngle) => ({ startAngle }), 0, 360)}
                {num(tr("props.length"), span, (len) => (len >= 360
                  // A full circle must be 0 → 360 in LVGL: keep the start via the rotation.
                  ? { startAngle: 0, endAngle: 360, rotation: (rot + start) % 360 || undefined }
                  : { endAngle: (start + Math.max(1, len)) % 360 }), 1, 360)}
              </FieldRow>
              <FieldRow>
                {num(tr("props.end"), end, (endAngle) => ({ endAngle }), 0, 360)}
                {num(tr("props.arcRotation"), rot, (rotation) => ({ rotation: rotation || undefined }), 0, 359)}
              </FieldRow>
              {num(k === "arc" ? tr("props.arcWidth") : tr("props.lineWidth"), w.width ?? (k === "arc" ? LV_ARC_WIDTH : 3), (width) => ({ width }), 1)}
              <div className={panelStyles.hint}>{tr("props.dialHint")}</div>
            </>
          );
        })()}
        {k === "arc" && (
          <CheckField label={tr("props.stretch")} value={!!w.stretch} onChange={(v) => onChange({ stretch: v || undefined })} />
        )}
        {k === "arc" && !w.stretch && w.w !== w.h && <div className={panelStyles.hint}>{tr("props.notStretched")}</div>}
        <CheckField label={tr("props.roundEnds")} value={w.rounded !== false} onChange={(v) => onChange({ rounded: v ? undefined : false })} />
        <CheckField label={tr("props.crop")} value={!!w.crop}
          onChange={(v) => onChange({ crop: v ? { x: 0, y: 0, w: w.w, h: Math.max(1, Math.round(w.h / 2)) } : undefined })} />
        {w.crop && (() => {
          const c = effectiveCrop(w) ?? { x: 0, y: 0, w: w.w, h: w.h };
          const set = (patch: Partial<typeof c>): Partial<SceneWidget> => ({ crop: { ...c, ...patch } });
          return (
            <>
              <FieldRow>
                {num(tr("props.cropX"), c.x, (x) => set({ x }), 0, w.w - 1)}
                {num(tr("props.cropY"), c.y, (y) => set({ y }), 0, w.h - 1)}
              </FieldRow>
              <FieldRow>
                {num(tr("props.cropWidth"), c.w, (cw) => set({ w: cw }), 1, w.w)}
                {num(tr("props.cropHeight"), c.h, (ch) => set({ h: ch }), 1, w.h)}
              </FieldRow>
              <div className={panelStyles.hint}>{tr("props.cropHint")}</div>
            </>
          );
        })()}
      </>)}

      {k === "spinner" && group("spinner", tr("scene.kinds.spinner"), <>
        <FieldRow>
          {num(tr("props.turnTime"), w.spinTime ?? 1000, (spinTime) => ({ spinTime }), 100)}
          {num(tr("props.arcLength"), w.spinArc ?? 200, (spinArc) => ({ spinArc }), 1, 359)}
        </FieldRow>
        {num(tr("props.arcWidth"), w.width ?? LV_ARC_WIDTH, (width) => ({ width }), 1)}
      </>)}

      {k === "line" && group("line", tr("scene.kinds.line"), <>
        {num(tr("props.lineWidth"), w.width ?? 2, (width) => ({ width }), 1)}
        {(w.points ?? []).length >= 3 && (w.closed
          ? <Button onClick={() => onChange({ closed: undefined })} style={{ alignSelf: "flex-start" }}>{tr("props.openLoop")}</Button>
          : <Button onClick={() => onChange({ closed: true })} style={{ alignSelf: "flex-start" }}>{tr("props.closeLoop")}</Button>)}
        {w.closed
          ? <CheckField label={tr("props.fill")} value={!!w.bg} onChange={(v) => onChange({ bg: v ? w.bg ?? "#2196f3" : undefined })} />
          : <div className={panelStyles.hint}>{tr("props.closeToFill")}</div>}
        {w.closed && w.bg && <ColorField label={tr("props.fillColour")} value={w.bg} onChange={(v) => onChange({ bg: v })} />}
        <CheckField label={tr("props.roundEnds")} value={w.rounded !== false} onChange={(v) => onChange({ rounded: v ? undefined : false })} />
        <FieldRow>
          {num(tr("props.dash"), w.dashWidth ?? 0, (dashWidth) => ({ dashWidth: dashWidth || undefined }), 0)}
          {num(tr("props.gap"), w.dashGap ?? 0, (dashGap) => ({ dashGap: dashGap || undefined }), 0)}
        </FieldRow>
        <div className={panelStyles.hint}>{tr("props.dashHint")}</div>
      </>)}

      {group("appearance", tr("props.appearance"), <>
        {k !== "image" && <ColorField label={colorLabel} value={w.color} onChange={(v) => onChange({ color: v })} />}
        {has("rect", "ellipse") && <CheckField label={tr("props.fill")} value={!!w.bg} onChange={(v) => onChange({ bg: v ? w.bg ?? "#2196f3" : undefined })} />}
        {!has("line", "led", "switch", "checkbox", "arcline") && !(has("rect", "ellipse") && !w.bg) && <ColorField label={bgLabel} value={w.bg} onChange={(v) => onChange({ bg: v })} />}
        {boxed && (
          <>
            <FieldRow>
              {num(tr("props.border"), w.border ?? 0, (border) => ({ border }), 0)}
              {k !== "ellipse" && num(tr("props.radius"), w.radius ?? 0, (radius) => ({ radius }), 0)}
            </FieldRow>
            {(w.border ?? 0) > 0 && <ColorField label={tr("props.borderColour")} value={w.borderColor} onChange={(v) => onChange({ borderColor: v })} />}
          </>
        )}
        {num(tr("props.opacity"), w.opacity ?? 100, (o) => ({ opacity: o >= 100 ? undefined : o }), 0, 100)}
      </>)}

      {textish && group("text", tr("props.textStyle"), <>
        <FieldRow>
          <SelectField grow label={tr("settings.code.fontSize")} value={String(w.font ?? 14)} options={FONT_SIZES.map((s): [string, string] => [String(s), `${s}`])} onChange={(v) => onChange({ font: Number(v) === 14 ? undefined : Number(v) as FontSize })} />
          {has("label", "textarea", "table") && (
            <SelectField grow label={tr("props.align")} value={w.align ?? "left"} options={[["left", tr("common.left")], ["center", tr("props.center")], ["right", tr("common.right")]]} onChange={(v) => onChange({ align: v === "left" ? undefined : v as TextAlign })} />
          )}
        </FieldRow>
        <FieldRow>
          {num(tr("props.letterSpacing"), w.letterSpace ?? 0, (v) => ({ letterSpace: v || undefined }))}
          {num(tr("props.lineSpacing"), w.lineSpace ?? 0, (v) => ({ lineSpace: v || undefined }))}
        </FieldRow>
      </>)}

      {k === "line" && group("points", tr("props.pointsGroup", { count: (w.points ?? []).length }), <>
        <div className={panelStyles.hint}>{tr("props.pointsHint")}</div>
        <TextAreaField label={tr("props.pointsText")} value={(w.points ?? []).map(([x, y]) => `${x}, ${y}`).join("\n")}
          onCommit={(v) => {
            const points = v.split("\n").map((l) => l.split(/[,\s]+/).map(Number)).filter((a) => a.length >= 2 && a.every(Number.isFinite)).map((a) => [Math.round(a[0]), Math.round(a[1])] as [number, number]);
            if (points.length >= 2) onChange(normalizeLine({ x: w.x, y: w.y, points }));
          }} />
      </>)}

      <CodeUsage code={usageFor(w, module)} />
      <DeleteButton onClick={onDelete} label={isContainer(k) && doc.widgets.some((o) => o.parent === w.uid) ? tr("props.deleteWithContents") : tr("common.delete")} />
    </PropertyPanel>
  );
}
