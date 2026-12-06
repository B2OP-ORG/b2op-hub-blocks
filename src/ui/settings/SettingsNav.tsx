import { useTranslation } from "react-i18next";
import { usePalette } from "../theme";
import { SECTIONS, type Section } from "./constants";

/** Section list on the left of the settings dialog. */
export function SettingsNav({ section, onSelect }: { section: Section; onSelect: (s: Section) => void }) {
  const p = usePalette();
  const { t } = useTranslation();
  return (
    <nav style={{ width: 190, flexShrink: 0, borderRight: `1px solid ${p.border}`, padding: "8px 0", overflowY: "auto", background: p.dark ? "#0a1014" : "#f3f9fb" }}>
      {SECTIONS.map((s) => (
        <button
          key={s}
          type="button"
          onClick={() => onSelect(s)}
          style={{
            display: "block",
            width: "100%",
            textAlign: "left",
            padding: "8px 16px",
            background: section === s ? p.activeBg : "none",
            border: "none",
            borderLeft: `3px solid ${section === s ? p.accent : "transparent"}`,
            color: p.text,
            fontWeight: section === s ? 700 : 400,
            cursor: "pointer",
            fontSize: 13,
          }}
        >
          {t(`settings.sections.${s}`)}
        </button>
      ))}
    </nav>
  );
}
