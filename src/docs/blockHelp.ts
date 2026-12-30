// Which documentation page explains a block or a panel. For context help (F1) in the desktop
// app, which gets this table from `npm run export-desktop`.

/** Page for each toolbox category, by category id. */
export const CATEGORY_HELP: Record<string, string> = {
  hub: "guide:getting-started",
  motor: "guide:motors",
  sensor: "guide:sensors",
  screen: "guide:screen",
  neopixel: "guide:getting-started#pins",
  pins: "guide:getting-started#pins",
  scenes: "guide:scenes",
  remote: "guide:app-controls",
  messages: "guide:messages",
  control: "guide:program-lifecycle",
  // No guide explains these yet; blocks in general are introduced there.
  logic: "guide:program-lifecycle",
  math: "guide:program-lifecycle",
  text: "guide:program-lifecycle",
  lists: "guide:program-lifecycle",
  variables: "guide:program-lifecycle",
  functions: "guide:program-lifecycle",
};

/** Categories whose page above says nothing about the blocks themselves. */
export const GENERAL_CATEGORIES = ["logic", "math", "text", "lists", "variables", "functions"];

/** The first pattern that fits a block's type gives its page. */
const BLOCK_HELP: [RegExp, string][] = [
  [/^hub_led_/, "guide:light"],
  [/^color_literal$/, "guide:colors-and-constants"],
  [/^(hub_button_|on_button_|hub_stop_callbacks$)/, "guide:buttons"],
  [/^hub_imu_/, "guide:motion-sensor"],
  [/^hub_lcd_|^lvgl_/, "guide:screen"],
  [/^hub_poweroff$/, "api:hub#powerOff"],
  [/^hub_quit$/, "api:hub#exit"],
  [/^hub_log_level$/, "api:hub.log#setLevel"],
  [/^port_/, "guide:ports"],
  [/^(motor_|basic_motor_)/, "guide:motors"],
  [/^(color_|distance_)/, "guide:sensors"],
  [/^(neopixel_|pin_)/, "guide:getting-started#pins"],
  [/^scene_/, "guide:scenes"],
  [/^remote_/, "guide:app-controls"],
  [/^net_/, "guide:messages"],
  [/^(when_program_starts|program_forever|hub_wait|controls_(repeat|repeat_ext|whileUntil|for|forEach|flow_statements))$/, "guide:program-lifecycle"],
];

/** The page about a block, or null when only its category's page is left. */
export function blockHelp(type: string): string | null {
  return BLOCK_HELP.find(([pattern]) => pattern.test(type))?.[1] ?? null;
}

/** Page for each panel and kind of editor of the desktop app. */
export const PLACE_HELP: Record<string, string> = {
  explorer: "guide:program-lifecycle",
  projects: "guide:program-lifecycle",
  devices: "guide:getting-started",
  inspector: "guide:ports",
  deviceFiles: "guide:program-lifecycle",
  console: "guide:getting-started",
  examples: "guide:examples",
  scene: "guide:scenes",
  remote: "guide:app-controls",
  blocks: "guide:program-lifecycle",
  python: "guide:getting-started",
};
