import { useState } from "react";
import { Trans, useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { FW_KEY } from "./constants";
import { GroupTitle, Note, Row, Select, Toggle } from "./settingsFields";
import { Button } from "../components/Button";
import { clearDataFlow, endGuestFlow, startGuestFlow } from "../actions/storage";
import { AUTO_LANGUAGE, LANGUAGES, currentLanguage, languageInfo, resolveLanguage, t as tr } from "../../i18n";
import { showChoice } from "../dialog";
import { flushSaves } from "../../project/backends/repo";

const browserLanguage = () => resolveLanguage(AUTO_LANGUAGE, navigator.languages ?? [navigator.language]);

/** Store the new language and offer to reload (it applies on page load). */
async function changeLanguage(setting: string): Promise<void> {
  const st = useApp.getState();
  if (setting === st.editorSettings.language) return;
  st.updateEditorSettings({ language: setting });
  const code = resolveLanguage(setting, navigator.languages ?? [navigator.language]);
  if (code === currentLanguage()) return;
  const language = languageInfo(code)?.name ?? code;
  const c = await showChoice(
    tr("settings.general.reloadTitle"),
    st.guest
      ? <Trans i18nKey="settings.general.reloadBodyGuest" values={{ language }} />
      : tr("settings.general.reloadBody", { language }),
    [
      { value: "later", label: tr("settings.general.reloadLater") },
      { value: "reload", label: tr("settings.general.reloadNow"), kind: st.guest ? "danger" : "primary" },
    ],
    "later",
  );
  if (c !== "reload") return;
  st.persist();
  await flushSaves().catch(() => {});
  location.reload();
}

export function GeneralSection() {
  const { t } = useTranslation();
  const settings = useApp((s) => s.editorSettings);
  const update = useApp((s) => s.updateEditorSettings);
  const guest = useApp((s) => s.guest);
  const [fwNotifs, setFwNotifs] = useState(() => {
    try { return localStorage.getItem(FW_KEY) !== "true"; } catch { return true; }
  });
  const auto = languageInfo(browserLanguage())?.name ?? browserLanguage();
  const languageOptions = [
    { value: AUTO_LANGUAGE, label: t("settings.general.languageAuto", { language: auto }) },
    ...LANGUAGES.map((l) => ({ value: l.code, label: l.name })),
  ];
  return (
    <>
      <GroupTitle>{t("settings.general.languageGroup")}</GroupTitle>
      <Row label={t("settings.general.language")} help={t("settings.general.languageHelp")}>
        <Select
          value={languageInfo(settings.language) ? settings.language : AUTO_LANGUAGE}
          options={languageOptions}
          onChange={(v) => void changeLanguage(v)}
        />
      </Row>
      <GroupTitle>{t("settings.general.appearance")}</GroupTitle>
      <Row label={t("settings.general.darkMode")} help={t("settings.general.darkModeHelp")}>
        <Toggle label={t("settings.general.darkMode")} checked={settings.darkMode} onChange={(v) => update({ darkMode: v })} />
      </Row>
      <GroupTitle>{t("settings.general.notifications")}</GroupTitle>
      <Row label={t("settings.general.fwNotifications")} help={t("settings.general.fwNotificationsHelp")}>
        <Toggle
          label={t("settings.general.fwNotifications")}
          checked={fwNotifs}
          onChange={(v) => {
            setFwNotifs(v);
            try { if (v) localStorage.removeItem(FW_KEY); else localStorage.setItem(FW_KEY, "true"); } catch { /* ignore */ }
          }}
        />
      </Row>
      <GroupTitle>{t("settings.general.privacy")}</GroupTitle>
      <Note><Trans i18nKey="settings.general.privacyNote" /></Note>
      <Row label={t("settings.general.guestSession")} help={guest ? t("settings.general.guestOnHelp") : t("settings.general.guestOffHelp")}>
        {guest
          ? <Button onClick={() => void endGuestFlow()}>{t("settings.general.endGuest")}</Button>
          : <Button onClick={() => void startGuestFlow()}>{t("settings.general.startGuest")}</Button>}
      </Row>
      <Row label={t("settings.general.clearData")} help={t("settings.general.clearDataHelp")}>
        <Button variant="danger" onClick={() => void clearDataFlow()}>{t("settings.general.clearDataButton")}</Button>
      </Row>
    </>
  );
}
