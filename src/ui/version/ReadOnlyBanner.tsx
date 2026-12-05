import { TriangleAlert } from "lucide-react";
import { APP_VERSION } from "../../version/versions";
import { newerDataVersion } from "../../project/dataVersion";
import { useApp } from "../../state/store";
import { usePalette } from "../theme";
import { readOnlyPrompt } from "./versionActions";

/** Strip across the top while this browser's data is from a newer version (nothing is saved). */
export function ReadOnlyBanner() {
  const p = usePalette();
  const guest = useApp((s) => s.guest);
  if (!newerDataVersion || guest) return null;
  return (
    <div
      role="status"
      style={{
        display: "flex", alignItems: "center", gap: 8, padding: "4px 10px", fontSize: 12, flexShrink: 0,
        background: p.dark ? "#3b2a06" : "#fef3c7", color: p.dark ? "#fde68a" : "#78350f",
        borderBottom: `1px solid ${p.dark ? "#78350f" : "#fcd34d"}`,
      }}
    >
      <TriangleAlert size={14} style={{ flexShrink: 0 }} />
      <span style={{ flex: 1, minWidth: 0 }}>
        Read-only: projects in this browser were saved by version {newerDataVersion}. Changes in {APP_VERSION} are kept until the tab closes, not saved.
      </span>
      <button
        type="button"
        onClick={() => void readOnlyPrompt(newerDataVersion!)}
        style={{ background: "transparent", border: "1px solid currentColor", color: "inherit", borderRadius: 4, padding: "1px 8px", cursor: "pointer", fontSize: 12, fontFamily: "inherit" }}
      >
        Options…
      </button>
    </div>
  );
}
