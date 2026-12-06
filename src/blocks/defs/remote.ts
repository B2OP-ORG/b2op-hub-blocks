import * as Blockly from "blockly/core";
import { controlSymbols, findSymbol, indicatorSymbols, remoteSymbols } from "../../remote/registry";
import type { RemoteSymbol, Role } from "../../remote/layout";
import { REMOTE_GET_BLOCK, remoteValueKind, type RemoteValueKind } from "../remoteKinds";
import { t } from "../../i18n";

export const REMOTE_COLOUR = "330";


/** Names a remote field lists: controls, indicators, or both ("any": what a program can send to). */
export type FieldRole = Role | "any";

/**
 * Dropdown of the project's remote names (controls and / or indicators). Unlike a
 * plain dropdown it keeps any value — a program may name a control that the
 * layout doesn't define (yet); such names show as "name (not defined)".
 */
export class FieldRemoteName extends Blockly.FieldDropdown {
  readonly role: FieldRole;
  /** Controls only: the value kind this field lists (others count as not defined). */
  readonly valueKind?: RemoteValueKind;

  constructor(role: FieldRole, value?: string, valueKind?: RemoteValueKind) {
    // getOptions() is overridden, so the generator passed here is never used.
    // (The base constructor already calls getOptions(), before `role` is set.)
    super(() => [[t("blockFields.none"), ""]]);
    this.role = role;
    this.valueKind = valueKind;
    // The base constructor picked its default before role / kind were set.
    this.setValue(value ?? this.symbols()[0]?.name ?? "");
  }

  static override fromJson(
    options: Blockly.FieldDropdownFromJsonConfig & { role?: FieldRole; value?: string; valueKind?: RemoteValueKind },
  ): FieldRemoteName {
    const role: FieldRole = options.role === "indicator" || options.role === "any" ? options.role : "control";
    return new FieldRemoteName(role, options.value, options.valueKind);
  }

  private symbols(): RemoteSymbol[] {
    const syms = this.role === "any" ? [...remoteSymbols()] : this.role === "indicator" ? indicatorSymbols() : controlSymbols();
    return this.valueKind ? syms.filter((s) => remoteValueKind(s.type) === this.valueKind) : syms;
  }

  /** Control with this name but of another value kind (wrong reporter block). */
  otherKindSymbol(): RemoteSymbol | undefined {
    const v = this.getValue();
    if (!v || !this.valueKind) return undefined;
    const s = findSymbol(this.role, v);
    return s && remoteValueKind(s.type) !== this.valueKind ? s : undefined;
  }

  private menuOptions(): Blockly.MenuOption[] {
    const syms = this.symbols();
    const opts: Blockly.MenuOption[] = syms.map((s) => [s.name, s.name]);
    const cur = this.getValue();
    if (cur && !syms.some((s) => s.name === cur)) opts.push([t("blockFields.notDefined", { name: cur }), cur]);
    if (!opts.length) opts.push([t("blockFields.none"), ""]);
    return opts;
  }

  // Options depend on the registry and the current value: never cache.
  override getOptions(): Blockly.MenuOption[] {
    return this.menuOptions();
  }

  // Text follows the registry, so a name that becomes (un)defined re-labels on rerender.
  protected override getText_(): string | null {
    const v = this.getValue();
    if (!v) return t("blockFields.none");
    return this.isDefined() ? v : t("blockFields.notDefined", { name: v });
  }

  protected override doClassValidation_(newValue?: string): string | null {
    return typeof newValue === "string" ? newValue : null;
  }

  /** Whether the current name is defined in the project's layouts. */
  isDefined(): boolean {
    const v = this.getValue();
    return !!v && this.symbols().some((s) => s.name === v);
  }
}

let fieldRegistered = false;
export function registerRemoteField(): void {
  if (fieldRegistered) return;
  fieldRegistered = true;
  Blockly.fieldRegistry.register("field_remote_name", FieldRemoteName);
  // Warn on names the layouts don't define (still allowed).
  Blockly.Extensions.register("remote_name_warning", function (this: Blockly.Block) {
    this.setOnChange(function (this: Blockly.Block) {
      if (this.isInFlyout) return;
      const f = this.getField("NAME");
      if (!(f instanceof FieldRemoteName)) return;
      const v = f.getValue();
      const what = f.role === "any" ? "any" : f.role === "indicator" ? "indicator" : f.valueKind ?? "control";
      const other = f.otherKindSymbol();
      this.setWarningText(!v
        ? t(`blockFields.remotePick.${what}`)
        : f.isDefined() ? null
        : other ? t(`blockFields.remoteWrongKind.${remoteValueKind(other.type)}`, { name: v })
        : t(`blockFields.remoteMissing.${what}`, { name: v }), "remote");
    });
  });
}

export const REMOTE_BLOCKS = [
  ...(Object.entries(REMOTE_GET_BLOCK) as [RemoteValueKind, string][]).map(([kind, type]) => ({
    type,
    args0: [{ type: "field_remote_name", name: "NAME", role: "control", valueKind: kind }],
    output: kind === "bool" ? "Boolean" : kind === "text" ? "String" : "Number",
    colour: REMOTE_COLOUR,
    extensions: ["remote_name_warning"],
  })),
  {
    // Type name kept from when it only set indicators (saved workspaces use it).
    type: "remote_set_indicator",
    args0: [
      { type: "field_remote_name", name: "NAME", role: "any" },
      { type: "input_value", name: "VALUE" },
    ],
    inputsInline: true,
    previousStatement: null,
    nextStatement: null,
    colour: REMOTE_COLOUR,
    extensions: ["remote_name_warning"],
  },
] as const;
