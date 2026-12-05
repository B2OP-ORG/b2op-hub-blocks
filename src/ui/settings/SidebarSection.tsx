import { useTranslation } from "react-i18next";
import { useApp } from "../../state/store";
import { DEFAULT_SIDEBAR_SETTINGS, SIDEBAR_TAB_IDS } from "../../settings/editorSettings";
import { DEFAULT_SIDEBAR_WIDTH } from "../../settings/storage";
import { usePalette } from "../theme";
import { Button } from "../components/Button";
import { GroupTitle, Row, Select } from "./settingsFields";

export function SidebarSection() {
  const p = usePalette();
  const { t } = useTranslation();
  const sb = useApp((s) => s.editorSettings.sidebar);
  const update = useApp((s) => s.updateEditorSettings);
  const setSidebarWidth = useApp((s) => s.setSidebarWidth);
  return (
    <>
      <GroupTitle onReset={() => { update({ sidebar: DEFAULT_SIDEBAR_SETTINGS }); setSidebarWidth(DEFAULT_SIDEBAR_WIDTH); }}>{t("settings.sidebar.layout")}</GroupTitle>
      <Row label={t("settings.sidebar.position")}>
        <Select value={sb.side} options={[{ value: "left", label: t("common.left") }, { value: "right", label: t("common.right") }]} onChange={(v) => update({ sidebar: { ...sb, side: v } })} />
      </Row>
      <Row label={t("settings.sidebar.width")} help={t("settings.sidebar.widthHelp")}>
        <Button onClick={() => setSidebarWidth(DEFAULT_SIDEBAR_WIDTH)}>{t("settings.sidebar.resetWidth")}</Button>
      </Row>
      <GroupTitle>{t("settings.sidebar.visibleTabs")}</GroupTitle>
      {SIDEBAR_TAB_IDS.map((tab) => {
        const shown = !sb.hiddenTabs.includes(tab);
        const lastShown = shown && SIDEBAR_TAB_IDS.filter((x) => !sb.hiddenTabs.includes(x)).length === 1;
        return (
          <Row key={tab} label={t(`sidebar.tabs.${tab}`)} help={lastShown ? t("settings.sidebar.lastTabHelp") : undefined}>
            <label style={{ display: "inline-flex", alignItems: "center", gap: 6, fontSize: 13, cursor: lastShown ? "default" : "pointer" }}>
              <input
                type="checkbox"
                checked={shown}
                disabled={lastShown}
                onChange={(e) => update({ sidebar: { ...sb, hiddenTabs: e.target.checked ? sb.hiddenTabs.filter((x) => x !== tab) : [...sb.hiddenTabs, tab] } })}
              />
              {shown ? t("common.shown") : t("common.hidden")}
            </label>
          </Row>
        );
      })}
      <div style={{ fontSize: 11, color: p.dimText, marginTop: 8 }}>{t("settings.sidebar.reorderHint")}</div>
    </>
  );
}
