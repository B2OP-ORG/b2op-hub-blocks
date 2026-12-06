import type { Block } from "blockly";
import { Order, type PythonGenerator } from "blockly/python";
import { needsLpf2 } from "../setup";
import { pyString } from "./remote";
import { NET_HANDLER_PARAMS } from "../defs/net";

/** `"go"` (the block's message name) as a Python string. */
export const netName = (block: Block) => pyString(String(block.getFieldValue("NAME") ?? ""));

/** `, to="Rex"` for a block sending to one hub; "" for every hub. */
function toArg(block: Block): string {
  const to = String(block.getFieldValue("TO") ?? "");
  return to ? `, to=${pyString(to)}` : "";
}

export function registerNetGenerators(gen: PythonGenerator): void {
  gen.forBlock["net_send"] = (block: Block) => {
    needsLpf2(gen);
    return `hub.net.send(${netName(block)}${toArg(block)})\n`;
  };
  gen.forBlock["net_send_value"] = (block: Block) => {
    needsLpf2(gen);
    const value = gen.valueToCode(block, "VALUE", Order.NONE) || "None";
    return `hub.net.send(${netName(block)}, ${value}${toArg(block)})\n`;
  };
  // The hat itself is written by workspaceToPython (codegen/pythonGen.ts).
  gen.forBlock["net_on_message"] = () => "";
  gen.forBlock["net_message_value"] = () => [NET_HANDLER_PARAMS[0], Order.ATOMIC];
  gen.forBlock["net_message_sender"] = () => [NET_HANDLER_PARAMS[1], Order.ATOMIC];
  gen.forBlock["net_received"] = (block: Block) => {
    needsLpf2(gen);
    return [`hub.net.received(${netName(block)})`, Order.FUNCTION_CALL];
  };
  gen.forBlock["net_last_value"] = (block: Block) => {
    needsLpf2(gen);
    return [`hub.net.last(${netName(block)})`, Order.FUNCTION_CALL];
  };
  gen.forBlock["net_wait"] = (block: Block) => {
    needsLpf2(gen);
    return `hub.net.wait(${netName(block)})\n`;
  };
  gen.forBlock["net_wait_timeout"] = (block: Block) => {
    needsLpf2(gen);
    const ms = gen.valueToCode(block, "MS", Order.NONE) || "0";
    return [`hub.net.wait(${netName(block)}, ${ms})`, Order.FUNCTION_CALL];
  };
  gen.forBlock["net_hub_name"] = () => {
    needsLpf2(gen);
    return ["hub.net.name()", Order.FUNCTION_CALL];
  };
}
