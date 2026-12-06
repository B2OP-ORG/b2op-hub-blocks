import { Trans, useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { GroupTitle, Note, Row, Toggle } from "./settingsFields";

export function DeviceSection() {
  const { t } = useTranslation();
  const settings = useApp((s) => s.editorSettings);
  const update = useApp((s) => s.updateEditorSettings);
  return (
    <>
      <GroupTitle>{t("settings.device.uploads")}</GroupTitle>
      <Note><Trans i18nKey="settings.device.uploadsNote" /></Note>
      <GroupTitle>{t("settings.device.fsAccess")}</GroupTitle>
      <Row label={t("settings.device.allowRoot")} help={<Trans i18nKey="settings.device.allowRootHelp" />}>
        <Toggle label={t("settings.device.allowRoot")} checked={settings.allowRoot} onChange={(v) => update({ allowRoot: v })} />
      </Row>
      <GroupTitle>{t("settings.device.connection")}</GroupTitle>
      <Row label={t("settings.device.autoReconnect")} help={<Trans i18nKey="settings.device.autoReconnectHelp" />}>
        <Toggle label={t("settings.device.autoReconnect")} checked={settings.autoReconnect} onChange={(v) => update({ autoReconnect: v })} />
      </Row>
      <GroupTitle>{t("settings.device.debugging")}</GroupTitle>
      <Row label={t("settings.device.bleEcho")} help={<Trans i18nKey="settings.device.bleEchoHelp" />}>
        <Toggle
          label={t("settings.device.bleEcho")}
          checked={settings.bleEchoOverUsb}
          onChange={(v) => {
            update({ bleEchoOverUsb: v });
            // Every USB-connected hub that supports it.
            const st = useApp.getState();
            for (const k of st.deviceOrder) {
              st.devices[k]?.handle.echo?.set(v).catch(() => { /* old firmware / link gone */ });
            }
          }}
        />
      </Row>
    </>
  );
}
