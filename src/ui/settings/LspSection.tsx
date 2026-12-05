import { Trans, useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { DEFAULT_EDITOR_SETTINGS, type LspMode } from "../../settings/editorSettings";
import { GroupTitle, Row, Select, TextInput } from "./settingsFields";

export function LspSection() {
  const { t } = useTranslation();
  const settings = useApp((s) => s.editorSettings);
  const update = useApp((s) => s.updateEditorSettings);
  return (
    <>
      <GroupTitle onReset={() => update({ lspMode: DEFAULT_EDITOR_SETTINGS.lspMode, lspRemoteUrl: DEFAULT_EDITOR_SETTINGS.lspRemoteUrl })}>{t("settings.lsp.languageServer")}</GroupTitle>
      <Row label={t("settings.lsp.mode")} help={t("settings.lsp.modeHelp")}>
        <Select<LspMode> value={settings.lspMode} options={[{ value: "worker", label: t("settings.lsp.worker") }, { value: "remote", label: t("settings.lsp.remote") }, { value: "off", label: t("common.off") }]} onChange={(v) => update({ lspMode: v })} />
      </Row>
      {settings.lspMode === "remote" && (
        <Row label={t("settings.lsp.serverUrl")} help={<Trans i18nKey="settings.lsp.serverUrlHelp" />}>
          <TextInput grow value={settings.lspRemoteUrl} onChange={(v) => update({ lspRemoteUrl: v })} />
        </Row>
      )}
    </>
  );
}
