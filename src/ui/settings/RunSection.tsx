import { Trans, useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { DEFAULT_AUTO_RELOAD, type AutoReloadRule, type AutoReloadSettings } from "../../settings/editorSettings";
import { RELOAD_KINDS, RELOAD_MODES } from "./constants";
import { GroupTitle, Note, NumberInput, Row, Select } from "./settingsFields";

export function RunSection() {
  const { t } = useTranslation();
  const ar = useApp((s) => s.editorSettings.autoReload);
  const update = useApp((s) => s.updateEditorSettings);
  const setRule = (kind: keyof AutoReloadSettings, patch: Partial<AutoReloadRule>) =>
    update({ autoReload: { ...ar, [kind]: { ...ar[kind], ...patch } } });
  return (
    <>
      <Note><Trans i18nKey="settings.run.reloadNote" /></Note>
      <GroupTitle onReset={() => update({ autoReload: DEFAULT_AUTO_RELOAD })}>{t("settings.run.autoReload")}</GroupTitle>
      <Note pad="2px 0 4px"><Trans i18nKey="settings.run.autoReloadNote" /></Note>
      {RELOAD_KINDS.map(({ kind, label, help }) => (
        <Row key={kind} label={t(label)} help={t(help)}>
          <Select value={ar[kind].mode} options={RELOAD_MODES.map((m) => ({ value: m.value, label: t(m.label) }))} onChange={(v) => setRule(kind, { mode: v })} />
          {ar[kind].mode === "delay" && (
            <NumberInput value={ar[kind].delaySec} min={0} max={60} step={0.5} onChange={(v) => setRule(kind, { delaySec: v })} suffix={t("settings.units.seconds")} />
          )}
        </Row>
      ))}
    </>
  );
}
