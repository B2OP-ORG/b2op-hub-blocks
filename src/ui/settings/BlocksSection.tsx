import { useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { DEFAULT_EDITOR_SETTINGS } from "../../settings/editorSettings";
import { GroupTitle, Row, Toggle } from "./settingsFields";

export function BlocksSection() {
  const { t } = useTranslation();
  const settings = useApp((s) => s.editorSettings);
  const update = useApp((s) => s.updateEditorSettings);
  return (
    <>
      <GroupTitle onReset={() => update({ showAdvanced: DEFAULT_EDITOR_SETTINGS.showAdvanced, toolboxBlockScale: DEFAULT_EDITOR_SETTINGS.toolboxBlockScale })}>{t("settings.blocks.toolbox")}</GroupTitle>
      <Row label={t("settings.blocks.showAdvanced")} help={t("settings.blocks.showAdvancedHelp")}>
        <Toggle label={t("settings.blocks.showAdvanced")} checked={settings.showAdvanced} onChange={(v) => update({ showAdvanced: v })} />
      </Row>
      <Row label={t("settings.blocks.blockSize")}>
        <input type="range" min={0.5} max={1.5} step={0.05} value={settings.toolboxBlockScale} onChange={(e) => update({ toolboxBlockScale: Number(e.target.value) })} style={{ flex: 1, minWidth: 0 }} />
        <span style={{ width: 44, textAlign: "right", fontSize: 12 }}>{t("settings.units.scale", { value: settings.toolboxBlockScale.toFixed(2) })}</span>
      </Row>
    </>
  );
}
