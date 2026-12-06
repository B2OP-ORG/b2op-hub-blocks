import * as Blockly from "blockly/core";
import { findScene, findSceneWidget, sceneList } from "../../scene/registry";
import {
  CHECK_KINDS, EVENT_KINDS, ITEM_KINDS, KIND_LABEL, type SceneKind,
} from "../../scene/model";
import { t } from "../../i18n";

export const SCENE_COLOUR = "300";

/** Widget kinds each widget field accepts. */
export const SCENE_FIELD_KINDS = {
  any: null,
  text: ["label", "button", "checkbox", "textarea", "qrcode"],
  setValue: ["bar", "arc", "slider", "roller", "dropdown", "tabview"],
  getValue: ["bar", "arc", "slider", "roller", "dropdown", "tabview", "list"],
  choice: ["list", "roller", "dropdown", "tabview"],
  items: ITEM_KINDS,
  check: CHECK_KINDS,
  checked: ["checkbox", "switch"],
  focus: ["button", "list", "roller", "dropdown", "slider", "checkbox", "switch", "scrollbox"],
  event: EVENT_KINDS,
  chart: ["chart"],
} as const satisfies Record<string, readonly SceneKind[] | null>;
export type SceneFieldKinds = keyof typeof SCENE_FIELD_KINDS;

/** "menu.label0" → ["menu", "label0"] (module paths may contain dots). */
export function splitWidgetRef(v: string): [string, string] {
  const i = v.lastIndexOf(".");
  return i < 0 ? ["", v] : [v.slice(0, i), v.slice(i + 1)];
}

/**
 * Dropdown of the project's scenes ("menu") or scene widgets ("menu.label0",
 * filtered by kind). Like the remote name field it keeps any value, so a
 * block survives a deleted widget; such values show as "(not defined)".
 */
export class FieldSceneRef extends Blockly.FieldDropdown {
  readonly what: "scene" | "widget";
  readonly kinds: SceneFieldKinds;

  constructor(what: "scene" | "widget", kinds: SceneFieldKinds = "any", value?: string) {
    super(() => [[t("blockFields.none"), ""]]);
    this.what = what;
    this.kinds = kinds;
    this.setValue(value ?? this.choices()[0]?.[1] ?? "");
  }

  static override fromJson(
    options: Blockly.FieldDropdownFromJsonConfig & { what?: "scene" | "widget"; kinds?: SceneFieldKinds; value?: string },
  ): FieldSceneRef {
    return new FieldSceneRef(options.what === "scene" ? "scene" : "widget", options.kinds ?? "any", options.value);
  }

  private choices(): [string, string][] {
    if (this.what === "scene") return sceneList().map((s) => [s.module, s.module]);
    const allowed = SCENE_FIELD_KINDS[this.kinds] as readonly SceneKind[] | null;
    return sceneList().flatMap((s) =>
      s.widgets.filter((w) => !allowed || allowed.includes(w.kind)).map((w): [string, string] => [`${s.module}.${w.name}`, `${s.module}.${w.name}`]));
  }

  override getOptions(): Blockly.MenuOption[] {
    const opts: Blockly.MenuOption[] = this.choices();
    const cur = this.getValue();
    if (cur && !opts.some((o) => o[1] === cur)) opts.push([t("blockFields.notDefined", { name: cur }), cur]);
    if (!opts.length) opts.push([t("blockFields.none"), ""]);
    return opts;
  }

  protected override getText_(): string | null {
    const v = this.getValue();
    if (!v) return t("blockFields.none");
    return this.problem() ? t("blockFields.notDefined", { name: v }) : v;
  }

  protected override doClassValidation_(newValue?: string): string | null {
    return typeof newValue === "string" ? newValue : null;
  }

  /** Why the value doesn't work, or null. */
  problem(): string | null {
    const v = this.getValue();
    if (!v) return this.what === "scene" ? t("blockFields.pickScene") : t("blockFields.pickWidget");
    if (this.what === "scene") return findScene(v) ? null : t("blockFields.noScene", { scene: v });
    const [m, name] = splitWidgetRef(v);
    if (!findScene(m)) return t("blockFields.noScene", { scene: m });
    const w = findSceneWidget(m, name);
    if (!w) return t("blockFields.noWidget", { scene: m, name });
    const allowed = SCENE_FIELD_KINDS[this.kinds] as readonly SceneKind[] | null;
    if (allowed && !allowed.includes(w.kind)) return t("blockFields.wrongWidget", { name, kind: KIND_LABEL[w.kind] });
    return null;
  }
}

/** Event reporter blocks: valid inside "when … is used" only. */
export const SCENE_EVENT_REPORTERS = ["scene_event_index", "scene_event_text", "scene_event_value"];

let registered = false;
export function registerSceneField(): void {
  if (registered) return;
  registered = true;
  Blockly.fieldRegistry.register("field_scene_ref", FieldSceneRef);
  Blockly.Extensions.register("scene_ref_warning", function (this: Blockly.Block) {
    this.setOnChange(function (this: Blockly.Block) {
      if (this.isInFlyout) return;
      const f = this.getField("SCENE") ?? this.getField("WIDGET");
      if (!(f instanceof FieldSceneRef)) return;
      this.setWarningText(f.problem(), "scene");
    });
  });
  Blockly.Extensions.register("scene_event_reporter_warning", function (this: Blockly.Block) {
    this.setOnChange(function (this: Blockly.Block) {
      if (this.isInFlyout) return;
      let b: Blockly.Block | null = this.getSurroundParent();
      while (b && b.type !== "scene_on_event") b = b.getSurroundParent();
      this.setWarningText(b ? null : t("blockFields.insideEvent"), "scene");
    });
  });
}

const widget = (kinds: SceneFieldKinds) => ({ type: "field_scene_ref", name: "WIDGET", what: "widget", kinds });
const scene = { type: "field_scene_ref", name: "SCENE", what: "scene" };
const stmt = { previousStatement: null, nextStatement: null, colour: SCENE_COLOUR, inputsInline: true };

export const SCENE_BLOCKS = [
  { type: "scene_show", args0: [scene], ...stmt, extensions: ["scene_ref_warning"] },
  { type: "scene_hide", args0: [scene], ...stmt, extensions: ["scene_ref_warning"] },
  { type: "scene_is_shown", args0: [scene], output: "Boolean", colour: SCENE_COLOUR, extensions: ["scene_ref_warning"] },
  { type: "scene_set_text", args0: [widget("text"), { type: "input_value", name: "TEXT", check: "String" }], ...stmt,
    extensions: ["scene_ref_warning"] },
  { type: "scene_set_value", args0: [widget("setValue"), { type: "input_value", name: "VALUE", check: "Number" }], ...stmt,
    extensions: ["scene_ref_warning"] },
  { type: "scene_get_value", args0: [widget("getValue")], output: "Number", colour: SCENE_COLOUR,
    extensions: ["scene_ref_warning"] },
  { type: "scene_selected_text", args0: [widget("choice")], output: "String", colour: SCENE_COLOUR,
    extensions: ["scene_ref_warning"] },
  { type: "scene_set_items", args0: [widget("items"), { type: "input_value", name: "ITEMS", check: "Array" }], ...stmt,
    extensions: ["scene_ref_warning"] },
  { type: "scene_set_checked", args0: [widget("check"), { type: "input_value", name: "STATE", check: "Boolean" }], ...stmt,
    extensions: ["scene_ref_warning"] },
  { type: "scene_is_checked", args0: [widget("checked")], output: "Boolean", colour: SCENE_COLOUR,
    extensions: ["scene_ref_warning"] },
  { type: "scene_set_color",
    args0: [{ type: "field_dropdown", name: "PART", options: [["colour", "MAIN"], ["background", "BG"]] }, widget("any"), { type: "input_value", name: "COLOR", check: "Number" }],
    ...stmt, extensions: ["scene_ref_warning"] },
  { type: "scene_set_visible",
    args0: [{ type: "field_dropdown", name: "SHOW", options: [["show", "SHOW"], ["hide", "HIDE"]] }, widget("any")],
    ...stmt, extensions: ["scene_ref_warning"] },
  { type: "scene_move",
    args0: [widget("any"), { type: "input_value", name: "X", check: "Number" }, { type: "input_value", name: "Y", check: "Number" }],
    ...stmt, extensions: ["scene_ref_warning"] },
  { type: "scene_focus", args0: [widget("focus")], ...stmt, extensions: ["scene_ref_warning"] },
  { type: "scene_chart_add", args0: [{ type: "input_value", name: "VALUE", check: "Number" }, widget("chart")], ...stmt,
    extensions: ["scene_ref_warning"] },
  { type: "scene_chart_points", args0: [widget("chart"), { type: "input_value", name: "COUNT", check: "Number" }], ...stmt,
    extensions: ["scene_ref_warning"] },
  {
    type: "scene_on_event",
    args0: [widget("event"), { type: "input_dummy" }, { type: "input_statement", name: "DO" }],
    colour: SCENE_COLOUR,
    extensions: ["scene_ref_warning"],
  },
  { type: "scene_event_index", output: "Number", colour: SCENE_COLOUR, extensions: ["scene_event_reporter_warning"] },
  { type: "scene_event_text", output: "String", colour: SCENE_COLOUR, extensions: ["scene_event_reporter_warning"] },
  { type: "scene_event_value", output: null, colour: SCENE_COLOUR, extensions: ["scene_event_reporter_warning"] },
] as const;
