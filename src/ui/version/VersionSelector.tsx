import { Check, ChevronDown } from "lucide-react";
import { APP_VERSION, compareVersions, versioned } from "../../version/versions";
import { openMenuAt, type MenuItem } from "../components/menuStore";
import { usePalette } from "../theme";
import { chooseVersion, refreshIndex, useVersions } from "./versionActions";
import { t } from "../../i18n";

/** "v2.7.0 ▾": lists the deployed versions; picking one switches to it. */
export function VersionSelector() {
  const p = usePalette();
  const index = useVersions((s) => s.index);
  const newer = !!index && compareVersions(index.latest, APP_VERSION) > 0;

  const open = async (el: HTMLElement) => {
    const idx = versioned() ? await refreshIndex() : null;
    const items: MenuItem[] = idx?.versions.length
      ? idx.versions.map((e) => ({
        label: `v${e.version}`,
        icon: e.version === APP_VERSION ? <Check size={13} /> : <span style={{ width: 13 }} />,
        hint: [e.version === APP_VERSION && t("version.current"), e.version === idx.latest && t("version.latest")].filter(Boolean).join(" · ") || undefined,
        onSelect: () => void chooseVersion(e.version),
      }))
      : [{ label: versioned() ? t("version.listUnavailable") : t("version.notDeployed"), disabled: true, onSelect: () => {} }];
    openMenuAt(el, items);
  };

  return (
    <button
      type="button"
      data-autoreload-ignore
      title={newer ? t("version.buttonNewer", { version: APP_VERSION, latest: index?.latest ?? "" }) : t("version.button", { version: APP_VERSION })}
      onClick={(e) => void open(e.currentTarget)}
      style={{
        display: "inline-flex", alignItems: "center", gap: 2, height: 22, padding: "0 5px", borderRadius: 4,
        border: "1px solid transparent", background: "transparent", color: p.dimText, cursor: "pointer",
        fontSize: 11, fontFamily: "inherit", flexShrink: 0, position: "relative",
      }}
    >
      v{APP_VERSION}
      <ChevronDown size={11} />
      {newer && (
        <span style={{ position: "absolute", top: 2, right: 1, width: 6, height: 6, borderRadius: 3, background: p.accent }} />
      )}
    </button>
  );
}
