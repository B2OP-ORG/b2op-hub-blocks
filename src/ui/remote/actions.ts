import { Gauge, Hash, Joystick, Lightbulb, MousePointerClick, SlidersHorizontal, TextCursorInput, ToggleRight, type LucideIcon } from "lucide-react";
import { useApp } from "../../state/store";
import { showAlert, showList, showPrompt } from "../dialog";
import {
  CONTROL_KINDS, DEFAULT_REMOTE_FILE, INDICATOR_KINDS, KIND_LABEL, emptyLayout, freeSpot, isRemoteFile, makeWidget,
  nameProblem, parseLayout, projectSymbols, serializeLayout, widgetSymbols, type RemoteSymbol, type WidgetKind,
} from "../../remote/layout";
import { setCreateRemoteNameHandler } from "../../remote/registry";
import { t } from "../../i18n";

/** The project's remote controller layout file (the first `.remote`), creating the default one if asked. */
function layoutFile(create: boolean): string | null {
  const s = useApp.getState();
  const existing = s.mfp.files.find((f) => isRemoteFile(f.name));
  if (existing) return existing.id;
  if (!create) return null;
  const [id] = s.addFilesToProject(s.mfp.id, [{ name: DEFAULT_REMOTE_FILE, content: serializeLayout(emptyLayout()) }], false);
  return id ?? null;
}

/** Open the project's remote controller (created on first use). */
export function openRemoteController(): void {
  const id = layoutFile(true);
  if (id) useApp.getState().openFile(id);
}

export const KIND_HINT: Record<WidgetKind, string> = {
  slider: t("remote.hints.slider"),
  switch: t("remote.hints.switch"),
  button: t("remote.hints.button"),
  joystick: t("remote.hints.joystick"),
  text_input: t("remote.hints.text_input"),
  display: t("remote.hints.display"),
  led: t("remote.hints.led"),
  gauge: t("remote.hints.gauge"),
};

/** Palette icon per widget kind. */
export const KIND_ICON: Record<WidgetKind, LucideIcon> = {
  slider: SlidersHorizontal,
  switch: ToggleRight,
  button: MousePointerClick,
  joystick: Joystick,
  text_input: TextCursorInput,
  display: Hash,
  led: Lightbulb,
  gauge: Gauge,
};

/** Palette groups. */
export const PALETTE_CATEGORIES: { id: string; title: string; kinds: WidgetKind[] }[] = [
  { id: "controls", title: t("remote.controls"), kinds: CONTROL_KINDS },
  { id: "indicators", title: t("remote.indicators"), kinds: INDICATOR_KINDS },
];

/**
 * "Create remote name…" from the block toolbox: pick a widget kind and a name,
 * then add that widget to the project's layout so the name is defined everywhere.
 */
export async function createRemoteNameFlow(): Promise<RemoteSymbol | null> {
  const kind = await showList(
    t("remote.newNameTitle"),
    [...CONTROL_KINDS, ...INDICATOR_KINDS].map((k) => ({ value: k, label: KIND_LABEL[k], detail: KIND_HINT[k] })),
    t("remote.newNameBody"),
  ) as WidgetKind | null;
  if (!kind) return null;
  // Controls and indicators share one set of names.
  const taken = new Set(projectSymbols(useApp.getState().mfp.files).map((s) => s.name));
  const name = await showPrompt(t("remote.newWidgetTitle", { kind: KIND_LABEL[kind] }), "", {
    placeholder: "name",
    confirmLabel: t("sceneEditor.create"),
    validate: (v) => nameProblem(v.trim(), kind) ?? (taken.has(v.trim()) ? t("remote.nameTaken", { name: v.trim() }) : null),
  });
  if (name === null) return null;
  const id = layoutFile(true);
  const st = useApp.getState();
  const file = st.mfp.files.find((f) => f.id === id);
  if (!file) return null;
  let layout;
  try {
    layout = parseLayout(file.content);
  } catch (e) {
    await showAlert(t("remote.changeFailed", { name: file.name }), (e as Error).message);
    return null;
  }
  const spot = freeSpot(layout);
  const w = makeWidget(kind, spot.x, spot.y, projectSymbols(st.mfp.files), name.trim());
  st.updateFile(file.id, serializeLayout({ ...layout, widgets: [...layout.widgets, w] }));
  return widgetSymbols(w, file.name)[0] ?? null;
}

setCreateRemoteNameHandler(createRemoteNameFlow);
