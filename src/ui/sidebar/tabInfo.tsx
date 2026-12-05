import { BookOpen, Cpu, FolderKanban, Files, Gauge, Lightbulb } from "lucide-react";
import type { SidebarTabId } from "../../settings/editorSettings";
import type { MessageKey } from "../../i18n";

/** Label (message key) and activity-bar icon of each sidebar tab. */
export const TAB_INFO: Record<SidebarTabId, { label: MessageKey; icon: React.ReactNode }> = {
  explorer: { label: "sidebar.tabs.explorer", icon: <Files size={20} /> },
  projects: { label: "sidebar.tabs.projects", icon: <FolderKanban size={20} /> },
  devices: { label: "sidebar.tabs.devices", icon: <Cpu size={20} /> },
  inspector: { label: "sidebar.tabs.inspector", icon: <Gauge size={20} /> },
  docs: { label: "sidebar.tabs.docs", icon: <BookOpen size={20} /> },
  examples: { label: "sidebar.tabs.examples", icon: <Lightbulb size={20} /> },
};
