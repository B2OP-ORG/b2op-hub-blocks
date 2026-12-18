/**
 * Plus and minus buttons on blocks instead of Blockly's mutator dialogs, from
 * @blockly/block-plus-minus (Apache-2.0, Copyright 2020 Google LLC). The plugin
 * replaces the mutators of text_join, lists_create_with and the procedure
 * definitions on import. Its `if` block can only add "else if"; the one here
 * also has a button for "else": "+ else" below the last branch while there is
 * none, and a minus on the else row to take it away.
 */
import * as Blockly from "blockly/core";
import "@blockly/block-plus-minus";
import { t } from "../i18n";

// The plugin's pictures (white plus and minus, 24×24 SVG), shown at 15×15.
export const PLUS_IMAGE =
  "data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAwMC" +
  "9zdmciIHZlcnNpb249IjEuMSIgd2lkdGg9IjI0IiBoZWlnaHQ9IjI0Ij48cGF0aCBkPSJNMT" +
  "ggMTBoLTR2LTRjMC0xLjEwNC0uODk2LTItMi0ycy0yIC44OTYtMiAybC4wNzEgNGgtNC4wNz" +
  "FjLTEuMTA0IDAtMiAuODk2LTIgMnMuODk2IDIgMiAybDQuMDcxLS4wNzEtLjA3MSA0LjA3MW" +
  "MwIDEuMTA0Ljg5NiAyIDIgMnMyLS44OTYgMi0ydi00LjA3MWw0IC4wNzFjMS4xMDQgMCAyLS" +
  "44OTYgMi0ycy0uODk2LTItMi0yeiIgZmlsbD0id2hpdGUiIC8+PC9zdmc+Cg==";
export const MINUS_IMAGE =
  "data:image/svg+xml;base64,PHN2ZyB4bWxucz0iaHR0cDovL3d3dy53My5vcmcvMjAw" +
  "MC9zdmciIHZlcnNpb249IjEuMSIgd2lkdGg9IjI0IiBoZWlnaHQ9IjI0Ij48cGF0aCBkPS" +
  "JNMTggMTFoLTEyYy0xLjEwNCAwLTIgLjg5Ni0yIDJzLjg5NiAyIDIgMmgxMmMxLjEwNCAw" +
  "IDItLjg5NiAyLTJzLS44OTYtMi0yLTJ6IiBmaWxsPSJ3aGl0ZSIgLz48L3N2Zz4K";

type Clicked = (block: IfBlock, arg: unknown) => void;

/** extraState as text, to tell whether a click changed it (the plugin's serialization_helper). */
function extraStateText(block: Blockly.Block): string {
  const state = block.saveExtraState?.();
  return state ? JSON.stringify(state) : "";
}

/** A picture that changes the block's shape when clicked, as one undoable step. */
function shapeButton(image: string, arg: unknown, action: Clicked): Blockly.FieldImage {
  return new Blockly.FieldImage(image, 15, 15, undefined, (field) => {
    const block = field.getSourceBlock() as IfBlock | null;
    if (!block || block.isInFlyout) return;
    Blockly.Events.setGroup(true);
    const before = extraStateText(block);
    action(block, arg);
    const after = extraStateText(block);
    if (before !== after) Blockly.Events.fire(new Blockly.Events.BlockChange(block, "mutation", null, before, after));
    Blockly.Events.setGroup(false);
  });
}

interface IfBlock extends Blockly.Block {
  elseIfCount_: number;
  hasElse_: boolean;
  updateShape_(elseIfs: number, hasElse: boolean): void;
  addElseIf_(): void;
  removeElseIf_(index?: number): void;
  setElse_(on: boolean): void;
}

const IF_MUTATOR = {
  elseIfCount_: 0,
  hasElse_: false,

  mutationToDom(this: IfBlock): Element | null {
    if (!this.elseIfCount_ && !this.hasElse_) return null;
    const container = Blockly.utils.xml.createElement("mutation");
    container.setAttribute("elseif", String(this.elseIfCount_));
    if (this.hasElse_) container.setAttribute("else", "1");
    return container;
  },

  domToMutation(this: IfBlock, xml: Element) {
    this.updateShape_(parseInt(xml.getAttribute("elseif") ?? "", 10) || 0, !!parseInt(xml.getAttribute("else") ?? "", 10));
  },

  saveExtraState(this: IfBlock): { elseIfCount?: number; hasElse?: boolean } | null {
    if (!this.elseIfCount_ && !this.hasElse_) return null;
    const state: { elseIfCount?: number; hasElse?: boolean } = {};
    if (this.elseIfCount_) state.elseIfCount = this.elseIfCount_;
    if (this.hasElse_) state.hasElse = true;
    return state;
  },

  loadExtraState(this: IfBlock, state: { elseIfCount?: number; hasElse?: boolean }) {
    this.updateShape_(state.elseIfCount || 0, !!state.hasElse);
  },

  updateShape_(this: IfBlock, elseIfs: number, hasElse: boolean) {
    this.setElse_(hasElse);
    while (this.elseIfCount_ < elseIfs) this.addElseIf_();
    while (this.elseIfCount_ > elseIfs) this.removeElseIf_();
  },

  /** "else if" with a minus to remove exactly this branch (the plugin's addElseIf_). */
  addElseIf_(this: IfBlock) {
    this.elseIfCount_++;
    this.appendValueInput("IF" + this.elseIfCount_)
      .setCheck("Boolean")
      .appendField(Blockly.Msg["CONTROLS_IF_MSG_ELSEIF"])
      .appendField(shapeButton(MINUS_IMAGE, this.elseIfCount_, (b, i) => b.removeElseIf_(i as number)), "MINUS" + this.elseIfCount_);
    this.appendStatementInput("DO" + this.elseIfCount_).appendField(Blockly.Msg["CONTROLS_IF_MSG_THEN"]);
    for (const name of ["ELSE", "ELSE_ADD"]) if (this.getInput(name)) this.moveInputBefore(name, null);
  },

  /** The plugin's removeElseIf_: blocks of later branches move up one. */
  removeElseIf_(this: IfBlock, index?: number) {
    if (this.elseIfCount_ === 0) return;
    if (index !== undefined && index !== this.elseIfCount_) {
      const first = index * 2;
      const inputs = this.inputList;
      for (const connection of [inputs[first].connection, inputs[first + 1].connection]) {
        if (connection?.isConnected()) connection.disconnect();
      }
      (this as unknown as Blockly.BlockSvg).bumpNeighbours?.();
      for (let i = first + 2, input; (input = this.inputList[i]); i++) {
        if (input.name === "ELSE" || input.name === "ELSE_ADD") break;
        const target = input.connection?.targetConnection;
        if (target) this.inputList[i - 2].connection?.connect(target);
      }
    }
    this.removeInput("IF" + this.elseIfCount_);
    this.removeInput("DO" + this.elseIfCount_);
    this.elseIfCount_--;
  },

  /** "else" with a minus, or a "+ else" row to add it. */
  setElse_(this: IfBlock, on: boolean) {
    this.hasElse_ = on;
    if (on) {
      this.removeInput("ELSE_ADD", true);
      if (!this.getInput("ELSE")) {
        this.appendStatementInput("ELSE")
          .appendField(Blockly.Msg["CONTROLS_IF_MSG_ELSE"])
          .appendField(shapeButton(MINUS_IMAGE, null, (b) => b.setElse_(false)), "MINUS_ELSE");
      }
    } else {
      this.removeInput("ELSE", true);
      if (!this.getInput("ELSE_ADD")) {
        this.appendDummyInput("ELSE_ADD")
          .appendField(shapeButton(PLUS_IMAGE, null, (b) => b.setElse_(true)), "PLUS_ELSE")
          .appendField(Blockly.Msg["CONTROLS_IF_MSG_ELSE"]);
      }
    }
  },
};

function ifHelper(this: IfBlock) {
  this.getInput("IF0")!.insertFieldAt(0, shapeButton(PLUS_IMAGE, null, (b) => b.addElseIf_()), "PLUS");
  this.setElse_(false);
}

let registered = false;

/** Our `if` mutator over the plugin's, and the plugin's untranslated label. Idempotent; after setLocale. */
export function registerPlusMinus(): void {
  Blockly.Msg["PROCEDURE_VARIABLE"] = t("blockFields.procedureVariable");
  if (registered) return;
  registered = true;
  if (Blockly.Extensions.isRegistered("controls_if_mutator")) Blockly.Extensions.unregister("controls_if_mutator");
  Blockly.Extensions.registerMutator("controls_if_mutator", IF_MUTATOR, ifHelper);
}
