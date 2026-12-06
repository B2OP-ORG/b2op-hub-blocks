// Messages between hubs (hub.net, firmware protocol 1.6+ / board feature "net").

import * as Blockly from "blockly/core";
import { projectHubNames } from "../netHubs";
import { t } from "../../i18n";

export const NET_COLOUR = "20";
/** "when I receive message …" hat. */
export const NET_HAT = "net_on_message";
/** Reporters valid only inside the hat. */
export const NET_EVENT_REPORTERS = ["net_message_value", "net_message_sender"];
/** Python names the generated handler takes (the hat reporters' code). */
export const NET_HANDLER_PARAMS = ["msg_value", "msg_sender"] as const;
/** Longest message name (bytes, firmware NET_MAX_NAME). */
export const NET_MAX_NAME = 32;

/**
 * Hub a message goes to: "every hub" ("") or a hub of the project by name.
 * Keeps any name, so a program can address a hub that isn't (yet) in the
 * project; such names show as "name (not in project)". Python → Blocks
 * captures it as free text (see `templateEmptyOrText`).
 */
export class FieldHubName extends Blockly.FieldDropdown {
  /** Python → Blocks templates: one variant for "" and one capturing any name. */
  readonly templateEmptyOrText = true;

  constructor(value?: string) {
    super(() => [[t("blockFields.everyHub"), ""]]);
    this.setValue(value ?? "");
  }

  static override fromJson(options: Blockly.FieldDropdownFromJsonConfig & { value?: string }): FieldHubName {
    return new FieldHubName(options.value);
  }

  // Options follow the project's hubs and the current value: never cache.
  override getOptions(): Blockly.MenuOption[] {
    const hubs = projectHubNames();
    const opts: Blockly.MenuOption[] = [[t("blockFields.everyHub"), ""], ...hubs.map((n): Blockly.MenuOption => [n, n])];
    const cur = this.getValue();
    if (cur && !hubs.includes(cur)) opts.push([t("blockFields.hubNotInProject", { name: cur }), cur]);
    return opts;
  }

  protected override getText_(): string | null {
    const v = this.getValue();
    if (!v) return t("blockFields.everyHub");
    return projectHubNames().includes(v) ? v : t("blockFields.hubNotInProject", { name: v });
  }

  protected override doClassValidation_(newValue?: string): string | null {
    return typeof newValue === "string" ? newValue : null;
  }
}

let registered = false;
export function registerNetField(): void {
  if (registered) return;
  registered = true;
  Blockly.fieldRegistry.register("field_hub_name", FieldHubName);
  // Message names are 1–32 bytes.
  Blockly.Extensions.register("net_name_warning", function (this: Blockly.Block) {
    this.setOnChange(function (this: Blockly.Block) {
      if (this.isInFlyout) return;
      const name = String(this.getFieldValue("NAME") ?? "");
      const bytes = new TextEncoder().encode(name).length;
      this.setWarningText(!name ? t("blockFields.messageNameEmpty")
        : bytes > NET_MAX_NAME ? t("blockFields.messageNameLong", { max: NET_MAX_NAME }) : null, "net");
    });
  });
  Blockly.Extensions.register("net_event_reporter_warning", function (this: Blockly.Block) {
    this.setOnChange(function (this: Blockly.Block) {
      if (this.isInFlyout) return;
      let b: Blockly.Block | null = this.getSurroundParent();
      while (b && b.type !== NET_HAT) b = b.getSurroundParent();
      this.setWarningText(b ? null : t("blockFields.insideMessage"), "net");
    });
  });
}

const name = { type: "field_input", name: "NAME", text: "go" };
const to = { type: "field_hub_name", name: "TO" };
const stmt = { previousStatement: null, nextStatement: null, colour: NET_COLOUR, inputsInline: true };

export const NET_BLOCKS = [
  { type: "net_send", args0: [name, to], ...stmt, extensions: ["net_name_warning"] },
  { type: "net_send_value", args0: [name, { type: "input_value", name: "VALUE" }, to], ...stmt, extensions: ["net_name_warning"] },
  {
    type: NET_HAT,
    args0: [name, { type: "input_dummy" }, { type: "input_statement", name: "DO" }],
    colour: NET_COLOUR,
    extensions: ["net_name_warning"],
  },
  { type: "net_message_value", output: null, colour: NET_COLOUR, extensions: ["net_event_reporter_warning"] },
  { type: "net_message_sender", output: "String", colour: NET_COLOUR, extensions: ["net_event_reporter_warning"] },
  { type: "net_received", args0: [name], output: "Boolean", colour: NET_COLOUR, extensions: ["net_name_warning"] },
  { type: "net_last_value", args0: [name], output: null, colour: NET_COLOUR, extensions: ["net_name_warning"] },
  { type: "net_wait", args0: [name], ...stmt, extensions: ["net_name_warning"] },
  { type: "net_wait_timeout", args0: [name, { type: "input_value", name: "MS", check: "Number" }], output: "Boolean", colour: NET_COLOUR,
    inputsInline: true, extensions: ["net_name_warning"] },
  { type: "net_hub_name", output: "String", colour: NET_COLOUR },
] as const;
