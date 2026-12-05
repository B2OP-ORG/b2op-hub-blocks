import { useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { DEFAULT_MONACO_SETTINGS, type MonacoSettings } from "../../settings/editorSettings";
import { FONT_PRESETS } from "./constants";
import { GroupTitle, NumberInput, Row, Select, TextInput, Toggle } from "./settingsFields";

/** Monaco options: font, indentation, display, cursor, editing, suggestions. */
export function CodeEditorSection() {
  const { t } = useTranslation();
  const m = useApp((s) => s.editorSettings.monaco);
  const update = useApp((s) => s.updateEditorSettings);
  const setM = (patch: Partial<MonacoSettings>) => update({ monaco: { ...m, ...patch } });
  const presetMatch = FONT_PRESETS.find((f) => f.value === m.fontFamily);
  const fontOptions = FONT_PRESETS.map((f) => ({ value: f.value, label: f.value ? f.label : t("settings.code.defaultMonospace") }));
  const autoClose = [
    { value: "languageDefined" as const, label: t("settings.code.languageDefault") },
    { value: "always" as const, label: t("common.always") },
    { value: "beforeWhitespace" as const, label: t("settings.code.beforeWhitespace") },
    { value: "never" as const, label: t("common.never") },
  ];
  const px = t("settings.units.px");
  /** On/off row whose toggle is labelled like the row. */
  const toggleRow = (label: string, key: { [K in keyof MonacoSettings]: MonacoSettings[K] extends boolean ? K : never }[keyof MonacoSettings], help?: string) => (
    <Row label={label} help={help}><Toggle label={label} checked={m[key]} onChange={(v) => setM({ [key]: v })} /></Row>
  );
  return (
    <>
      <GroupTitle onReset={() => update({ monaco: DEFAULT_MONACO_SETTINGS })}>{t("settings.code.font")}</GroupTitle>
      <Row label={t("settings.code.fontSize")}><NumberInput value={m.fontSize} min={8} max={32} onChange={(v) => setM({ fontSize: v })} suffix={px} /></Row>
      <Row label={t("settings.code.fontFamily")} help={t("settings.code.fontFamilyHelp")}>
        <div style={{ display: "flex", flexDirection: "column", gap: 4, width: "100%" }}>
          <Select
            value={presetMatch ? presetMatch.value : "__custom"}
            options={[...fontOptions, { label: t("common.custom"), value: "__custom" }]}
            onChange={(v) => setM({ fontFamily: v === "__custom" ? (m.fontFamily || "monospace") : v })}
          />
          {!presetMatch && <TextInput value={m.fontFamily} onChange={(v) => setM({ fontFamily: v })} placeholder={t("settings.code.customFontPlaceholder")} />}
        </div>
      </Row>
      {toggleRow(t("settings.code.ligatures"), "fontLigatures", t("settings.code.ligaturesHelp"))}
      <Row label={t("settings.code.lineHeight")} help={t("settings.code.lineHeightHelp")}><NumberInput value={m.lineHeight} min={0} max={60} onChange={(v) => setM({ lineHeight: v })} suffix={px} /></Row>

      <GroupTitle>{t("settings.code.indentation")}</GroupTitle>
      <Row label={t("settings.code.tabSize")}><Select value={String(m.tabSize)} options={[2, 4, 8].map((n) => ({ value: String(n), label: t("settings.code.tabSizeOption", { count: n }) }))} onChange={(v) => setM({ tabSize: Number(v) })} /></Row>
      {toggleRow(t("settings.code.insertSpaces"), "insertSpaces", t("settings.code.insertSpacesHelp"))}
      {toggleRow(t("settings.code.detectIndentation"), "detectIndentation", t("settings.code.detectIndentationHelp"))}

      <GroupTitle>{t("settings.code.display")}</GroupTitle>
      <Row label={t("settings.code.wordWrap")}>
        <Select value={m.wordWrap} options={[{ value: "off", label: t("common.off") }, { value: "on", label: t("settings.code.wrapAtEdge") }, { value: "wordWrapColumn", label: t("settings.code.wrapAtColumn") }, { value: "bounded", label: t("settings.code.wrapBounded") }]} onChange={(v) => setM({ wordWrap: v })} />
      </Row>
      {(m.wordWrap === "wordWrapColumn" || m.wordWrap === "bounded") && (
        <Row label={t("settings.code.wrapColumn")}><NumberInput value={m.wordWrapColumn} min={20} max={300} onChange={(v) => setM({ wordWrapColumn: v })} /></Row>
      )}
      <Row label={t("settings.code.lineNumbers")}><Select value={m.lineNumbers} options={[{ value: "on", label: t("common.on") }, { value: "relative", label: t("settings.code.relative") }, { value: "off", label: t("common.off") }]} onChange={(v) => setM({ lineNumbers: v })} /></Row>
      {toggleRow(t("settings.code.minimap"), "minimap")}
      {m.minimap && <Row label={t("settings.code.minimapSide")}><Select value={m.minimapSide} options={[{ value: "right", label: t("common.right") }, { value: "left", label: t("common.left") }]} onChange={(v) => setM({ minimapSide: v })} /></Row>}
      <Row label={t("settings.code.showWhitespace")}>
        <Select value={m.renderWhitespace} options={[{ value: "none", label: t("common.never") }, { value: "selection", label: t("settings.code.wsSelection") }, { value: "boundary", label: t("settings.code.wsBoundary") }, { value: "trailing", label: t("settings.code.wsTrailing") }, { value: "all", label: t("common.always") }]} onChange={(v) => setM({ renderWhitespace: v })} />
      </Row>
      <Row label={t("settings.code.highlightLine")}>
        <Select value={m.renderLineHighlight} options={[{ value: "line", label: t("settings.code.hlLine") }, { value: "gutter", label: t("settings.code.hlGutter") }, { value: "all", label: t("settings.code.hlAll") }, { value: "none", label: t("common.off") }]} onChange={(v) => setM({ renderLineHighlight: v })} />
      </Row>
      {toggleRow(t("settings.code.stickyScroll"), "stickyScroll", t("settings.code.stickyScrollHelp"))}
      {toggleRow(t("settings.code.folding"), "folding")}
      {toggleRow(t("settings.code.bracketColours"), "bracketPairColorization")}
      {toggleRow(t("settings.code.bracketGuides"), "bracketPairGuides")}
      {toggleRow(t("settings.code.indentGuides"), "indentationGuides")}

      <GroupTitle>{t("settings.code.cursorScrolling")}</GroupTitle>
      <Row label={t("settings.code.cursorStyle")}>
        <Select value={m.cursorStyle} options={[{ value: "line", label: t("settings.code.cursorLine") }, { value: "line-thin", label: t("settings.code.cursorLineThin") }, { value: "block", label: t("settings.code.cursorBlock") }, { value: "block-outline", label: t("settings.code.cursorBlockOutline") }, { value: "underline", label: t("settings.code.cursorUnderline") }, { value: "underline-thin", label: t("settings.code.cursorUnderlineThin") }]} onChange={(v) => setM({ cursorStyle: v })} />
      </Row>
      <Row label={t("settings.code.cursorBlinking")}>
        <Select value={m.cursorBlinking} options={[{ value: "blink", label: t("settings.code.blinkBlink") }, { value: "smooth", label: t("settings.code.blinkSmooth") }, { value: "phase", label: t("settings.code.blinkPhase") }, { value: "expand", label: t("settings.code.blinkExpand") }, { value: "solid", label: t("settings.code.blinkSolid") }]} onChange={(v) => setM({ cursorBlinking: v })} />
      </Row>
      <Row label={t("settings.code.smoothCaret")}>
        <Select value={m.cursorSmoothCaretAnimation} options={[{ value: "off", label: t("common.off") }, { value: "explicit", label: t("settings.code.smoothCaretExplicit") }, { value: "on", label: t("common.always") }]} onChange={(v) => setM({ cursorSmoothCaretAnimation: v })} />
      </Row>
      {toggleRow(t("settings.code.smoothScrolling"), "smoothScrolling")}
      {toggleRow(t("settings.code.scrollPastEnd"), "scrollBeyondLastLine")}
      {toggleRow(t("settings.code.wheelZoom"), "mouseWheelZoom")}

      <GroupTitle>{t("settings.code.editing")}</GroupTitle>
      <Row label={t("settings.code.autoCloseBrackets")}>
        <Select value={m.autoClosingBrackets} options={autoClose} onChange={(v) => setM({ autoClosingBrackets: v })} />
      </Row>
      <Row label={t("settings.code.autoCloseQuotes")}>
        <Select value={m.autoClosingQuotes} options={autoClose} onChange={(v) => setM({ autoClosingQuotes: v })} />
      </Row>

      <GroupTitle>{t("settings.code.suggestions")}</GroupTitle>
      {toggleRow(t("settings.code.quickSuggestions"), "quickSuggestions", t("settings.code.quickSuggestionsHelp"))}
      {toggleRow(t("settings.code.suggestPreview"), "suggestPreview")}
      <Row label={t("settings.code.acceptOnEnter")} help={t("settings.code.acceptOnEnterHelp")}>
        <Select value={m.acceptSuggestionOnEnter} options={[{ value: "on", label: t("common.on") }, { value: "smart", label: t("settings.code.smart") }, { value: "off", label: t("common.off") }]} onChange={(v) => setM({ acceptSuggestionOnEnter: v })} />
      </Row>
      {toggleRow(t("settings.code.parameterHints"), "parameterHints", t("settings.code.parameterHintsHelp"))}
    </>
  );
}
