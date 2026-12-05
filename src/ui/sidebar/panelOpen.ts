import { useApp } from "../../state/store";

/** Whether the side panel (not just the activity bar) is shown. */
export function useSidebarPanelOpen(): boolean {
  return useApp((s) => {
    const sb = s.editorSettings.sidebar;
    return !s.sidebarCollapsed && sb.tabOrder.some((t) => !sb.hiddenTabs.includes(t));
  });
}
