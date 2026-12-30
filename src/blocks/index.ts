import * as Blockly from "blockly/core";
import "blockly/blocks";
import { registerPlusMinus } from "./plusMinus";
import { pythonGenerator } from "blockly/python";
import { getBlocklyMessages, messageFor } from "../i18n";
import { EVENT_BLOCKS, HUB_BLOCKS } from "./defs/hub";
import { MOTOR_BLOCKS } from "./defs/motor";
import { SENSOR_BLOCKS } from "./defs/sensor";
import { ADVANCED_HUB_BLOCKS } from "./defs/advanced_hub";
import { ADVANCED_MOTOR_BLOCKS } from "./defs/advanced_motor";
import { LVGL_BLOCKS } from "./defs/lvgl";
import { NEOPIXEL_BLOCKS } from "./defs/neopixel";
import { RAW_BLOCKS } from "./defs/raw";
import { REMOTE_BLOCKS, registerRemoteField } from "./defs/remote";
import { SCENE_BLOCKS, registerSceneField } from "./defs/scene";
import { PIN_BLOCKS, registerPinField } from "./defs/pins";
import { NET_BLOCKS, registerNetField } from "./defs/net";
import { registerHubGenerators } from "./generators/hub";
import { registerMotorGenerators } from "./generators/motor";
import { registerSensorGenerators } from "./generators/sensor";
import { registerAdvancedHubGenerators } from "./generators/advanced_hub";
import { registerAdvancedMotorGenerators } from "./generators/advanced_motor";
import { registerLvglGenerators } from "./generators/lvgl";
import { registerNeopixelGenerators } from "./generators/neopixel";
import { registerRawGenerators } from "./generators/raw";
import { registerRemoteGenerators } from "./generators/remote";
import { registerSceneGenerators } from "./generators/scene";
import { registerPinGenerators } from "./generators/pins";
import { registerNetGenerators } from "./generators/net";
import { registerLoopSleepOverrides } from "./generators/loops";
import { registerTextGenerators, relaxTextInputs } from "./generators/text";
import { registerVariableGenerators } from "./generators/variables";

interface BlockDef {
  type: string;
  args0?: readonly { type: string; name?: string; options?: readonly (readonly [string, string])[] }[];
  [key: string]: unknown;
}

/**
 * A block definition with its texts from the catalog: `blocks.<type>.message`
 * (message0), `.tooltip`, and dropdown labels (`blocks.<type>.options.<FIELD>.<value>`,
 * else the shared `blocks.options.<FIELD>.<value>`, else the def's own label).
 */
export function localizeBlock(def: BlockDef): object {
  const k = `blocks.${def.type}`;
  const message0 = messageFor(`${k}.message`);
  // i18n-ignore: developer error
  if (message0 === undefined) throw new Error(`No message for block "${def.type}" in the catalog (${k}.message)`);
  const label = (field: string, value: string, fallback: string) =>
    messageFor(`${k}.options.${field}.${value}`) ?? messageFor(`blocks.options.${field}.${value}`) ?? fallback;
  return {
    ...def,
    message0,
    tooltip: messageFor(`${k}.tooltip`),
    args0: def.args0?.map((a) => (a.type === "field_dropdown" && a.name && Array.isArray(a.options)
      ? { ...a, options: a.options.map(([l, v]) => [label(a.name!, v, l), v]) }
      : a)),
  };
}

/** Every custom block definition (structure only; texts come from the catalog). */
export const BLOCK_DEFS: readonly BlockDef[] = [
  ...EVENT_BLOCKS,
  ...HUB_BLOCKS,
  ...MOTOR_BLOCKS,
  ...SENSOR_BLOCKS,
  ...ADVANCED_HUB_BLOCKS,
  ...ADVANCED_MOTOR_BLOCKS,
  ...LVGL_BLOCKS,
  ...NEOPIXEL_BLOCKS,
  ...RAW_BLOCKS,
  ...REMOTE_BLOCKS,
  ...SCENE_BLOCKS,
  ...PIN_BLOCKS,
  ...NET_BLOCKS,
] as unknown as readonly BlockDef[];

let registered = false;

/** Register all custom block defs + Python generators. Idempotent. */
export function registerAllBlocks(): void {
  if (registered) return;
  registered = true;
  Blockly.setLocale(getBlocklyMessages());
  // Plus and minus buttons instead of mutator dialogs (after setLocale: it sets a message).
  registerPlusMinus();
  registerRemoteField();
  registerSceneField();
  registerPinField();
  registerNetField();
  const defs = BLOCK_DEFS;
  Blockly.defineBlocksWithJsonArray(defs.map(localizeBlock));
  // Strip the leading/trailing quote glyphs from the built-in `text` block by
  // replacing Blockly's "text_quotes" extension with a no-op. Extension is
  // applied per-instance during init; unregistering the original prevents the
  // quote image fields from being inserted.
  if (Blockly.Extensions.isRegistered("text_quotes")) {
    Blockly.Extensions.unregister("text_quotes");
  }
  Blockly.Extensions.register("text_quotes", function () { /* no quotes */ });
  relaxTextInputs();
  // Python convention (PEP 8): 4-space indent everywhere in generated code.
  pythonGenerator.INDENT = "    ";
  registerHubGenerators(pythonGenerator);
  registerMotorGenerators(pythonGenerator);
  registerSensorGenerators(pythonGenerator);
  registerAdvancedHubGenerators(pythonGenerator);
  registerAdvancedMotorGenerators(pythonGenerator);
  registerLvglGenerators(pythonGenerator);
  registerNeopixelGenerators(pythonGenerator);
  registerRawGenerators(pythonGenerator);
  registerRemoteGenerators(pythonGenerator);
  registerSceneGenerators(pythonGenerator);
  registerPinGenerators(pythonGenerator);
  registerNetGenerators(pythonGenerator);
  registerLoopSleepOverrides(pythonGenerator);
  registerTextGenerators(pythonGenerator);
  registerVariableGenerators(pythonGenerator);
}

export { pythonGenerator };
