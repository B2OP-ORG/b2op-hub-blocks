import { Cpu } from "lucide-react";
import { useApp } from "../../state/store";
import { boardSourceText, type EffectiveBoard } from "../../device/projectBoard";
import { usePalette } from "../theme";
import { t } from "../../i18n";

/**
 * Board the toolbox follows (BlocklyView places it beside the toolbox). Click:
 * the Hubs & device dialog (project board, per-file boards).
 */
export function BoardChip({ board }: { board: EffectiveBoard }) {
  const p = usePalette();
  const label = board.profile?.label ?? board.modelName;
  const auto = board.source === "connected" || board.source === "default";
  const title = [boardSourceText(board), !board.profile && t("board.unseen"), t("board.clickToChoose")].filter(Boolean).join(" ");
  return (
    <button
      type="button"
      title={title}
      aria-label={t("board.chipLabel", { board: label })}
      onClick={() => useApp.getState().setShowHubs(true)}
      style={{
        display: "flex", alignItems: "center", gap: 5, maxWidth: 220,
        padding: "4px 9px", borderRadius: 999, cursor: "pointer",
        border: `1px solid ${board.profile ? p.border : p.warnBorder}`,
        background: board.profile ? p.surface : p.warnBg,
        color: board.profile ? p.text : p.warnText,
        fontSize: 11, fontWeight: 600, boxShadow: `0 1px 3px ${p.shadow}`,
      }}
    >
      <Cpu size={12} style={{ flex: "none" }} />
      <span style={{ overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}>{label}</span>
      {(auto || board.source === "file") && (
        <span style={{ fontWeight: 400, color: p.dimText, whiteSpace: "nowrap" }}>
          {board.source === "file" ? t("board.fileTag") : "auto"}
        </span>
      )}
    </button>
  );
}
