import { usePalette } from "../theme";
import { RunToolbar } from "../workspace/RunToolbar";
import { VersionSelector } from "../version/VersionSelector";

/** Bar above the side panel: editor version selector · Run / Reload / Stop / Upload. */
export function SidebarHeader() {
  const p = usePalette();
  return (
    <div style={{
      display: "flex", alignItems: "center", flexWrap: "wrap", gap: 2, minHeight: 30, padding: "2px 0 2px 4px",
      borderBottom: `1px solid ${p.border}`, flexShrink: 0,
    }}>
      <VersionSelector />
      <span style={{ marginLeft: "auto", display: "flex", minWidth: 0 }}><RunToolbar /></span>
    </div>
  );
}
