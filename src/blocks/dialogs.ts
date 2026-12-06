// Blockly's prompts / alerts / confirms (create / rename variable, delete
// variable, function names, …) as the app's styled dialogs instead of the
// browser's window.prompt.

import * as Blockly from "blockly/core";
import { showAlert, showConfirm, showPrompt } from "../ui/dialog/api";
import { NEOPIXEL_VAR_TYPE } from "./defs/neopixel";
import { t } from "../i18n";

/** Blockly messages end in ":" ("New variable name:"): fine as a dialog title without it. */
const title = (message: string) => message.replace(/:\s*$/, "");

let installed = false;
export function installBlocklyDialogs(): void {
  if (installed) return;
  installed = true;
  Blockly.dialog.setPrompt((message, defaultValue, callback) => {
    void showPrompt(title(message), defaultValue).then(callback);
  });
  Blockly.dialog.setAlert((message, callback) => {
    void showAlert(message).then(() => callback?.());
  });
  Blockly.dialog.setConfirm((message, callback) => {
    void showConfirm(message).then(callback);
  });
}

/**
 * "Create strip…": asks for a name (unused by any variable, so the Python
 * names stay as typed) and creates a NeoPixel variable. Resolves to the name,
 * or null when cancelled.
 */
export async function createStripVariable(workspace: Blockly.Workspace): Promise<string | null> {
  const taken = (n: string) => workspace.getVariableMap().getAllVariables().some((v) => v.getName().toLowerCase() === n.toLowerCase());
  let initial = "strip";
  for (let i = 2; taken(initial); i++) initial = `strip${i}`;
  const name = await showPrompt(t("toolbox.newStripTitle"), initial, {
    body: t("toolbox.newStripBody"),
    confirmLabel: t("sceneEditor.create"),
    validate: (v) => {
      const n = v.trim();
      if (!n) return t("devices.enterName");
      if (taken(n)) return t("toolbox.nameUsed", { name: n });
      return null;
    },
  });
  if (name === null) return null;
  const n = name.trim();
  workspace.getVariableMap().createVariable(n, NEOPIXEL_VAR_TYPE);
  return n;
}
