// Scenes: LVGL screens laid out in the scene editor. Pure data helpers (no
// React, no store).
//
// A scene lives in an ordinary `<module>.py` project file whose first line is
// `# __scene__: <json>` (the editable SceneDoc) followed by the Python the
// scene editor generates from it (see codegen.ts). Programs `import <module>`
// and call `<module>.show()`; every widget is a module global (`label0`, …).

import { newId } from "../utils/id";
import { t } from "../i18n";

export const SCENE_FORMAT = "b2op-scene";
export const SCENE_VERSION = 1;
export const SCENE_HEADER_PREFIX = "# __scene__: ";
/** Hub LCD resolution (ST7735, landscape). */
export const SCREEN_W = 160;
export const SCREEN_H = 128;

export type SceneKind =
  // display
  | "label" | "panel" | "line" | "bar" | "arc" | "led" | "spinner" | "image" | "qrcode"
  | "chart" | "scale" | "table" | "textarea"
  // drawn shapes
  | "rect" | "ellipse" | "arcline"
  // focusable (driven by the hub buttons)
  | "button" | "list" | "roller" | "dropdown" | "slider" | "checkbox" | "switch"
  | "scrollbox" | "tabview";

export type FontSize = 14 | 16 | 24;
export const FONT_SIZES: FontSize[] = [14, 16, 24];
export type TextAlign = "left" | "center" | "right";
/** LVGL label long modes, in lv_label_long_mode_t order. */
export const LONG_MODES = ["wrap", "dots", "scroll", "circular", "clip"] as const;
export type LongMode = (typeof LONG_MODES)[number];
/** LVGL arc modes, in lv_arc_mode_t order. */
export const ARC_MODES = ["normal", "symmetrical", "reverse"] as const;
export type ArcMode = (typeof ARC_MODES)[number];
/** LVGL bar modes used here, in lv_bar_mode_t order. */
export const BAR_MODES = ["normal", "symmetrical"] as const;
export type BarMode = (typeof BAR_MODES)[number];

export interface SceneWidget {
  /** Stable key (not shown). */
  uid: string;
  kind: SceneKind;
  /** Python identifier: the module global holding the widget. */
  name: string;
  /** Container widget uid (panel / scrollbox / tabview); absent = scene root. */
  parent?: string;
  /** tabview parent only: index of the tab the widget sits on. */
  tab?: number;
  /** Position relative to the parent's top-left corner (LCD pixels). */
  x: number;
  y: number;
  w: number;
  h: number;
  /** Start hidden (show it from code). */
  hidden?: boolean;
  /** Rotation of the whole widget around its box centre (degrees, clockwise, 0..359; absent = 0). Lines rotate their points instead. */
  angle?: number;

  // ── Appearance (absent = LVGL theme default) ──
  /** Text / indicator / line / LED colour, "#rrggbb". */
  color?: string;
  /** Background colour, "#rrggbb". */
  bg?: string;
  border?: number;
  borderColor?: string;
  radius?: number;
  font?: FontSize;
  align?: TextAlign;
  /** Whole-widget opacity, 0..100 % (absent = 100). */
  opacity?: number;
  /** Extra space between letters / lines of text (px). */
  letterSpace?: number;
  lineSpace?: number;

  // ── Kind-specific ──
  /** label / button / checkbox / textarea text; qrcode data. */
  text?: string;
  longMode?: LongMode;
  /** bar / arc / slider / scale range; chart y range. */
  min?: number;
  max?: number;
  /** bar / arc / slider value; roller / dropdown / tabview selected index. */
  value?: number;
  /** checkbox / switch checked; led on. */
  checked?: boolean;
  /** list / roller / dropdown options; tabview tab names. */
  items?: string[];
  /** list only: LVGL symbol name per item ("" = none), e.g. "PLAY". */
  icons?: string[];
  /** line: points relative to the widget position. */
  points?: [number, number][];
  /** line: joined back to its first point (and filled with `bg` when set). */
  closed?: boolean;
  /** arc: stretch the circle to fill a non-square box (LVGL transform; arc strokes always do). */
  stretch?: boolean;
  /** line width / arc width. */
  width?: number;
  /** line / arc / arc stroke: round line ends (absent = line: true, arcs: theme default). */
  rounded?: boolean;
  /** line: dash length / gap (px; LVGL dashes horizontal and vertical segments only). */
  dashWidth?: number;
  dashGap?: number;
  /** arc / arc stroke: background start / end angle (degrees, 0 = 3 o'clock, clockwise). */
  startAngle?: number;
  endAngle?: number;
  /** arc / arc stroke: visible window, relative to the widget box (absent = all of it). */
  crop?: { x: number; y: number; w: number; h: number };
  /** arc / arc stroke: rotation of the angles (degrees). */
  rotation?: number;
  arcMode?: ArcMode;
  /** bar / slider: symmetrical fills from 0. */
  barMode?: BarMode;
  /** spinner: one turn (ms) / arc length (degrees). */
  spinTime?: number;
  spinArc?: number;
  /** image: PNG path (relative to the scene file, or absolute like /sd/x.png). */
  src?: string;
  /** image: resizing keeps the aspect ratio (absent = true; editor only). */
  keepAspect?: boolean;
  /** chart: initial values (one series). */
  values?: number[];
  chartType?: "line" | "bar";
  /** chart: number of points / bars shown (absent = number of start values, at least 2). */
  pointCount?: number;
  /** scale: total ticks / major tick every n. */
  ticks?: number;
  majorEvery?: number;
  /** table: cell text, row-major. */
  cells?: string[][];
  /** tabview: tab bar height. */
  barSize?: number;
}

export interface SceneDoc {
  format: typeof SCENE_FORMAT;
  version: number;
  /** Scene background, "#rrggbb". */
  bg: string;
  widgets: SceneWidget[];
}

export const KIND_LABEL: Record<SceneKind, string> = {
  label: t("scene.kinds.label"),
  panel: t("scene.kinds.panel"),
  line: t("scene.kinds.line"),
  bar: t("scene.kinds.bar"),
  arc: t("scene.kinds.arc"),
  led: t("scene.kinds.led"),
  spinner: t("scene.kinds.spinner"),
  image: t("scene.kinds.image"),
  qrcode: t("scene.kinds.qrcode"),
  chart: t("scene.kinds.chart"),
  scale: t("scene.kinds.scale"),
  table: t("scene.kinds.table"),
  textarea: t("scene.kinds.textarea"),
  button: t("scene.kinds.button"),
  list: t("scene.kinds.list"),
  roller: t("scene.kinds.roller"),
  dropdown: t("scene.kinds.dropdown"),
  slider: t("scene.kinds.slider"),
  checkbox: t("scene.kinds.checkbox"),
  switch: t("scene.kinds.switch"),
  scrollbox: t("scene.kinds.scrollbox"),
  tabview: t("scene.kinds.tabview"),
  rect: t("scene.kinds.rect"),
  ellipse: t("scene.kinds.ellipse"),
  arcline: t("scene.kinds.arcline"),
};

export const DISPLAY_KINDS: SceneKind[] = [
  "label", "panel", "line", "bar", "arc", "led", "spinner", "image", "qrcode", "chart", "scale", "table", "textarea",
  "rect", "ellipse", "arcline",
];
export const INPUT_KINDS: SceneKind[] = [
  "button", "list", "roller", "dropdown", "slider", "checkbox", "switch", "scrollbox", "tabview",
];
/** Kinds that can hold child widgets. */
export const CONTAINER_KINDS: SceneKind[] = ["panel", "scrollbox", "tabview"];
/** Kinds that report events to `<module>.on(name, cb)`. */
export const EVENT_KINDS: SceneKind[] = ["button", "list", "roller", "dropdown", "slider", "checkbox", "switch", "tabview"];
/** Kinds with a number value (`set value` / `value of` blocks). */
export const VALUE_KINDS: SceneKind[] = ["bar", "arc", "slider", "roller", "dropdown", "tabview", "list"];
/** Kinds with on/off state. */
export const CHECK_KINDS: SceneKind[] = ["checkbox", "switch", "led"];
/** Kinds with a text. */
export const TEXT_KINDS: SceneKind[] = ["label", "button", "checkbox", "textarea", "qrcode"];
/** Kinds with an option list. */
export const ITEM_KINDS: SceneKind[] = ["list", "roller", "dropdown"];

export const isContainer = (k: SceneKind) => CONTAINER_KINDS.includes(k);

/** What `<module>.on(name, cb)` passes to `cb`, per kind. */
export function eventArgs(kind: SceneKind): ("index" | "text" | "value")[] {
  switch (kind) {
    case "button": return [];
    case "list": case "roller": case "dropdown": case "tabview": return ["index", "text"];
    case "slider": case "checkbox": case "switch": return ["value"];
    default: return [];
  }
}

/** LVGL symbols usable as list item icons (lv.SYMBOL.<name>). */
export const SYMBOLS = [
  "", "PLAY", "PAUSE", "STOP", "PREV", "NEXT", "LEFT", "RIGHT", "UP", "DOWN", "OK", "CLOSE", "PLUS", "MINUS",
  "SETTINGS", "HOME", "POWER", "REFRESH", "LIST", "EDIT", "TRASH", "SAVE", "FILE", "DIRECTORY", "IMAGE", "AUDIO",
  "VIDEO", "VOLUME_MAX", "MUTE", "BELL", "WARNING", "CHARGE", "BATTERY_FULL", "BLUETOOTH", "WIFI", "USB", "GPS",
  "EYE_OPEN", "LOOP", "SHUFFLE", "BULLET",
];

// ── Header (scene file = header line + generated Python) ──────────────────────

export function isSceneContent(content: string): boolean {
  return content.startsWith(SCENE_HEADER_PREFIX);
}

export interface SplitScene {
  doc: SceneDoc | null;
  /** Problem parsing the header, when it is present but broken. */
  error: string | null;
  body: string;
}

export function splitSceneHeader(content: string): SplitScene {
  if (!isSceneContent(content)) return { doc: null, error: null, body: content };
  const nl = content.indexOf("\n");
  const header = (nl === -1 ? content : content.slice(0, nl)).replace(/\r$/, "");
  const body = nl === -1 ? "" : content.slice(nl + 1);
  try {
    return { doc: parseScene(header.slice(SCENE_HEADER_PREFIX.length)), error: null, body };
  } catch (e) {
    return { doc: null, error: (e as Error).message, body };
  }
}

export function withSceneHeader(doc: SceneDoc, body: string): string {
  return `${SCENE_HEADER_PREFIX}${JSON.stringify(doc)}\n${body}`;
}

// ── Parse / serialize ─────────────────────────────────────────────────────────

export function emptyScene(): SceneDoc {
  return { format: SCENE_FORMAT, version: SCENE_VERSION, bg: "#000000", widgets: [] };
}

/** Parse the header JSON. Throws with a user-facing message. */
export function parseScene(json: string): SceneDoc {
  let raw: unknown;
  try {
    raw = JSON.parse(json);
  } catch (e) {
    throw new Error(t("scene.errors.badJson", { error: (e as Error).message }));
  }
  const r = raw as Partial<SceneDoc> | null;
  if (!r || typeof r !== "object" || r.format !== SCENE_FORMAT || !Array.isArray(r.widgets)) {
    throw new Error(t("scene.errors.notScene"));
  }
  if (typeof r.version === "number" && r.version > SCENE_VERSION) {
    throw new Error(t("scene.errors.newer", { version: r.version }));
  }
  const widgets = r.widgets
    .filter((w): w is SceneWidget =>
      !!w && typeof w === "object" && typeof w.kind === "string" && w.kind in KIND_LABEL && typeof w.name === "string")
    .map((w) => {
      // Only a missing position / size falls back to a default: every other field
      // absent means "LVGL default" (e.g. a cleared fill), so it must stay absent.
      const d = defaultsFor(w.kind);
      return {
        ...w,
        x: typeof w.x === "number" ? w.x : 0,
        y: typeof w.y === "number" ? w.y : 0,
        w: typeof w.w === "number" ? w.w : d.w ?? 10,
        h: typeof w.h === "number" ? w.h : d.h ?? 10,
        uid: typeof w.uid === "string" && w.uid ? w.uid : newUid(),
      };
    });
  // Drop dangling parents (container deleted by hand-editing).
  const uids = new Set(widgets.map((w) => w.uid));
  for (const w of widgets) if (w.parent && !uids.has(w.parent)) delete w.parent;
  return { format: SCENE_FORMAT, version: SCENE_VERSION, bg: typeof r.bg === "string" ? r.bg : "#000000", widgets };
}

export function tryParseScene(json: string): SceneDoc | null {
  try { return parseScene(json); } catch { return null; }
}

export function newUid(): string {
  return newId();
}

/** Kind-specific defaults (size + options). */
export function defaultsFor(kind: SceneKind): Partial<SceneWidget> {
  switch (kind) {
    case "label": return { w: 80, h: 16, text: t("scene.defaults.text"), color: "#ffffff" };
    case "panel": return { w: 60, h: 40, bg: "#2196f3", radius: 4, border: 0 };
    case "line": return { w: 60, h: 20, points: [[0, 0], [60, 20]], width: 2, color: "#ffffff" };
    case "bar": return { w: 100, h: 10, min: 0, max: 100, value: 50 };
    case "arc": return { w: 60, h: 60, min: 0, max: 100, value: 50, width: 6 };
    case "led": return { w: 16, h: 16, color: "#ff0000", checked: true };
    case "spinner": return { w: 32, h: 32, width: 4 };
    case "image": return { w: 32, h: 32, src: "image.png" };
    case "qrcode": return { w: 64, h: 64, text: "https://example.com" };
    case "chart": return { w: 120, h: 60, min: 0, max: 100, values: [10, 40, 30, 70, 50], chartType: "line", pointCount: 5 };
    case "scale": return { w: 120, h: 24, min: 0, max: 100, ticks: 11, majorEvery: 5 };
    case "table": return { w: 140, h: 60, cells: [["A", "1"], ["B", "2"]] };
    case "textarea": return { w: 140, h: 48, text: t("scene.defaults.textarea") };
    case "button": return { w: 60, h: 24, text: "OK" };
    case "list": return { w: 120, h: 80, items: [t("scene.defaults.listStart"), t("scene.defaults.listSettings"), t("scene.defaults.listAbout")], icons: ["PLAY", "SETTINGS", ""] };
    case "roller": return { w: 80, h: 60, items: [t("scene.defaults.one"), t("scene.defaults.two"), t("scene.defaults.three")], value: 0 };
    case "dropdown": return { w: 100, h: 24, items: [t("scene.defaults.low"), t("scene.defaults.medium"), t("scene.defaults.high")], value: 0 };
    case "slider": return { w: 100, h: 8, min: 0, max: 100, value: 50 };
    case "checkbox": return { w: 80, h: 20, text: t("scene.defaults.checkbox"), checked: false };
    case "switch": return { w: 40, h: 20, checked: false };
    case "scrollbox": return { w: 120, h: 80, border: 1 };
    case "tabview": return { w: 160, h: 128, items: [t("scene.defaults.tabN", { n: 1 }), t("scene.defaults.tabN", { n: 2 })], value: 0, barSize: 20 };
    case "rect": return { w: 40, h: 24, bg: "#2196f3", border: 0, radius: 0 };
    case "ellipse": return { w: 32, h: 32, bg: "#2196f3", border: 0 };
    case "arcline": return { w: 48, h: 48, startAngle: 180, endAngle: 0, width: 3, color: "#ffffff" };
  }
}

// ── Names ─────────────────────────────────────────────────────────────────────

const PY_KEYWORDS = new Set([
  "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del",
  "elif", "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
  "not", "or", "pass", "raise", "return", "try", "while", "with", "yield",
]);

/** Globals every generated scene module defines itself. */
export const MODULE_NAMES = new Set([
  "lv", "root", "group", "show", "hide", "is_shown", "on", "set_items", "selected_index", "selected_text", "set_qr",
]);

/** How many points / bars a chart shows (LVGL point count, at least 2). */
export function chartPointCount(w: Pick<SceneWidget, "values" | "pointCount">): number {
  return Math.max(2, Math.round(w.pointCount ?? w.values?.length ?? 0));
}

/** The start values a chart keeps: the last `chartPointCount` ones (older ones would scroll out). */
export function chartStartValues(w: Pick<SceneWidget, "values" | "pointCount">): number[] {
  return (w.values ?? []).slice(-chartPointCount(w));
}

/** Extra module globals a widget brings along (besides its own name). */
export function helperGlobals(w: Pick<SceneWidget, "kind" | "name">): string[] {
  switch (w.kind) {
    case "button": return [`${w.name}_label`];
    case "chart": return [`${w.name}_series`];
    case "image": return [`${w.name}_dsc`];
    case "tabview": return [`${w.name}_tabs`];
    case "line": return [`${w.name}_points`, `${w.name}_tris`];
    case "arcline": return [`${w.name}_clip`];
    case "arc": return [`${w.name}_clip`];
    case "list": return [`${w.name}_buttons`];
    default: return [];
  }
}

export function isIdentifier(name: string): boolean {
  return /^[A-Za-z_][A-Za-z0-9_]*$/.test(name) && !PY_KEYWORDS.has(name);
}

/** Problem with a widget name inside `doc` (ignoring widget `uid`), or null. */
export function nameProblem(name: string, doc: SceneDoc, uid?: string, kind?: SceneKind): string | null {
  if (!name) return t("scene.errors.nameEmpty");
  if (!isIdentifier(name) || name.startsWith("_")) return t("scene.errors.nameWidgetChars");
  if (MODULE_NAMES.has(name)) return t("scene.errors.nameModuleUses", { name });
  const taken = new Set<string>(MODULE_NAMES);
  for (const w of doc.widgets) {
    if (w.uid === uid) continue;
    taken.add(w.name);
    for (const h of helperGlobals(w)) taken.add(h);
  }
  if (taken.has(name)) return t("scene.errors.nameTaken");
  if (kind && helperGlobals({ kind, name }).some((h) => taken.has(h))) return t("scene.errors.nameHelperClash");
  return null;
}

/** Module name problem for a scene file name (without .py), or null. */
export function moduleNameProblem(name: string): string | null {
  if (!name) return t("scene.errors.nameEmpty");
  if (!isIdentifier(name)) return t("scene.errors.nameModuleChars");
  if (["hub", "lpf2", "lvgl", "remote", "time", "sys", "math", "main"].includes(name)) return t("scene.errors.nameHidesBuiltin", { name });
  return null;
}

/** `<kind>0`, `<kind>1`, … — first one free in `doc`. */
export function uniqueName(kind: SceneKind, doc: SceneDoc): string {
  for (let n = 0; ; n++) {
    const name = `${kind}${n}`;
    if (!nameProblem(name, doc, undefined, kind)) return name;
  }
}

export function makeWidget(kind: SceneKind, x: number, y: number, doc: SceneDoc, parent?: string, tab?: number): SceneWidget {
  const w = {
    uid: newUid(),
    kind,
    name: uniqueName(kind, doc),
    x: Math.round(x),
    y: Math.round(y),
    w: 0,
    h: 0,
    ...defaultsFor(kind),
  } as SceneWidget;
  if (parent) w.parent = parent;
  if (tab !== undefined) w.tab = tab;
  return w;
}

// ── Tree helpers ──────────────────────────────────────────────────────────────

export function childrenOf(doc: SceneDoc, parent: string | undefined, tab?: number): SceneWidget[] {
  return doc.widgets.filter((w) => w.parent === parent && (tab === undefined || (w.tab ?? 0) === tab));
}

/** `uid` and every widget nested inside it. */
export function subtree(doc: SceneDoc, uid: string): Set<string> {
  const out = new Set([uid]);
  let grew = true;
  while (grew) {
    grew = false;
    for (const w of doc.widgets) if (w.parent && out.has(w.parent) && !out.has(w.uid)) { out.add(w.uid); grew = true; }
  }
  return out;
}

/** Widgets ordered parents-first, keeping the document (z-) order otherwise. */
export function creationOrder(doc: SceneDoc): SceneWidget[] {
  const out: SceneWidget[] = [];
  const visit = (parent: string | undefined) => {
    for (const w of doc.widgets) if (w.parent === parent) { out.push(w); if (isContainer(w.kind)) visit(w.uid); }
  };
  visit(undefined);
  return out;
}

/** "#rrggbb" → "0xRRGGBB" (invalid → fallback). */
export function hexColor(c: string | undefined, fallback = "0x000000"): string {
  const m = /^#?([0-9a-f]{6})$/i.exec(c ?? "");
  return m ? `0x${m[1].toUpperCase()}` : fallback;
}

/** Python module path of a scene file: "scenes/menu.py" → "scenes.menu". */
export function moduleOfPath(path: string): string {
  return path.replace(/\.py$/i, "").split("/").join(".");
}

