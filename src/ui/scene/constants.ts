import {
  BatteryMedium, ChartLine, Circle, Gauge, GalleryVerticalEnd, Image as ImageIcon, LayoutPanelTop, Lightbulb, List, LoaderCircle,
  MousePointerClick, PanelsTopLeft, PenLine, QrCode, Rainbow, Ruler, ScrollText, Slash, SlidersHorizontal, Spline, Square,
  SquareCheck, SquareChevronDown, Table, TextCursorInput, ToggleRight, Type, type LucideIcon,
} from "lucide-react";
import type { SceneKind } from "../../scene/model";
import { t } from "../../i18n";

/** CSS px per LCD px at 100% zoom. */
export const BASE = 3;
/** LCD px of canvas around the screen. */
export const MARGIN = 16;

/** Palette chip tooltips. */
export const KIND_HINT: Record<SceneKind, string> = {
  label: t("scene.hints.label"),
  panel: t("scene.hints.panel"),
  line: t("scene.hints.line"),
  bar: t("scene.hints.bar"),
  arc: t("scene.hints.arc"),
  led: t("scene.hints.led"),
  spinner: t("scene.hints.spinner"),
  image: t("scene.hints.image"),
  qrcode: t("scene.hints.qrcode"),
  chart: t("scene.hints.chart"),
  scale: t("scene.hints.scale"),
  table: t("scene.hints.table"),
  textarea: t("scene.hints.textarea"),
  button: t("scene.hints.button"),
  list: t("scene.hints.list"),
  roller: t("scene.hints.roller"),
  dropdown: t("scene.hints.dropdown"),
  slider: t("scene.hints.slider"),
  checkbox: t("scene.hints.checkbox"),
  switch: t("scene.hints.switch"),
  scrollbox: t("scene.hints.scrollbox"),
  tabview: t("scene.hints.tabview"),
  rect: t("scene.hints.rect"),
  ellipse: t("scene.hints.ellipse"),
  arcline: t("scene.hints.arcline"),
};

/** Palette / outline icon per widget kind. */
export const KIND_ICON: Record<SceneKind, LucideIcon> = {
  label: Type, textarea: TextCursorInput, table: Table,
  bar: BatteryMedium, arc: Gauge, led: Lightbulb, spinner: LoaderCircle, chart: ChartLine, scale: Ruler,
  button: MousePointerClick, list: List, roller: GalleryVerticalEnd, dropdown: SquareChevronDown, slider: SlidersHorizontal,
  checkbox: SquareCheck, switch: ToggleRight,
  panel: LayoutPanelTop, scrollbox: ScrollText, tabview: PanelsTopLeft,
  image: ImageIcon, qrcode: QrCode,
  line: Slash, rect: Square, ellipse: Circle, arcline: Rainbow,
};

// Labels are translated when this module loads (after the UI language).

/** Palette label when it differs from KIND_LABEL (tells the gauge from the stroke). */
export const PALETTE_LABEL: Partial<Record<SceneKind, string>> = { arc: t("scene.arcGauge") };

/** Draw tools: pick one, then draw on the screen. */
export type DrawTool = "line" | "polyline" | "pen" | "rect" | "ellipse" | "arcline";

export const DRAW_TOOLS: { tool: DrawTool; label: string; icon: LucideIcon; hint: string }[] = [
  { tool: "line", label: t("scene.draw.line"), icon: Slash, hint: t("scene.draw.lineHint") },
  { tool: "polyline", label: t("scene.draw.polyline"), icon: Spline, hint: t("scene.draw.polylineHint") },
  { tool: "pen", label: t("scene.draw.pen"), icon: PenLine, hint: t("scene.draw.penHint") },
  { tool: "rect", label: t("scene.draw.rect"), icon: Square, hint: t("scene.draw.rectHint") },
  { tool: "ellipse", label: t("scene.draw.ellipse"), icon: Circle, hint: t("scene.draw.ellipseHint") },
  { tool: "arcline", label: t("scene.draw.arcline"), icon: Rainbow, hint: t("scene.draw.arclineHint") },
];

/** Palette categories (the Draw tools come first, separately). */
export const PALETTE_CATEGORIES: { id: string; title: string; kinds: SceneKind[] }[] = [
  { id: "text", title: t("scene.categories.text"), kinds: ["label", "textarea", "table"] },
  { id: "indicators", title: t("scene.categories.indicators"), kinds: ["bar", "arc", "led", "spinner", "chart", "scale"] },
  { id: "inputs", title: t("scene.categories.inputs"), kinds: ["button", "list", "roller", "dropdown", "slider", "checkbox", "switch"] },
  { id: "containers", title: t("scene.categories.containers"), kinds: ["panel", "scrollbox", "tabview"] },
  { id: "media", title: t("scene.categories.media"), kinds: ["image", "qrcode"] },
];

/** Property groups folded until opened (remembered per user, see useFoldState). */
export const PROP_FOLDED_BY_DEFAULT = ["points"];

/** Arc shape presets (start → end, clockwise, 0° = right). */
export const ARC_PRESETS: { id: string; label: string; start: number; end: number }[] = [
  { id: "full", label: t("scene.arcPresets.full"), start: 0, end: 360 },
  { id: "gauge", label: t("scene.arcPresets.gauge"), start: 135, end: 45 },
  { id: "top", label: t("scene.arcPresets.top"), start: 180, end: 0 },
  { id: "bottom", label: t("scene.arcPresets.bottom"), start: 0, end: 180 },
  { id: "left", label: t("scene.arcPresets.left"), start: 90, end: 270 },
  { id: "right", label: t("scene.arcPresets.right"), start: 270, end: 90 },
  { id: "tr", label: t("scene.arcPresets.tr"), start: 270, end: 0 },
  { id: "tl", label: t("scene.arcPresets.tl"), start: 180, end: 270 },
  { id: "br", label: t("scene.arcPresets.br"), start: 0, end: 90 },
  { id: "bl", label: t("scene.arcPresets.bl"), start: 90, end: 180 },
];
