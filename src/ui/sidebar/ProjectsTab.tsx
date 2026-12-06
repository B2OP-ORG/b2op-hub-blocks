import { useRef, useState } from "react";
import {
  ArrowRightToLine, Copy, Download, Ellipsis, FolderOpen, FolderTree, Folder, HardDrive, Import, Monitor, Pencil, Plus,
  RefreshCw, Save, Trash2, Unplug, Upload, UserRound, X,
} from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { useApp, type RootInfo } from "../../state/store";
import type { ProjectMeta } from "../../project/storage";
import { isOnDisk } from "../../project/backends/types";
import { folderAccessSupported } from "../../project/backends/handles";
import { uploadProject, projectRoot } from "../../run/deviceSync";
import { openContextMenu, openMenuAt, type MenuItem } from "../components/menuStore";
import { deleteProjectFlow, downloadProjectZip, importZipFlow, newProjectFlow, renameProjectFlow } from "../actions";
import {
  copyToBrowserFlow, moveToWorkspaceFlow, endGuestFlow, openFolderFlow, openFromHubFlow, openWorkspaceFlow,
  saveToFolderFlow, startGuestFlow,
} from "../actions/storage";
import { IconButton } from "../components/IconButton";
import { ListRow, RowDetail, RowLabel } from "../components/ListRow";
import { PanelHeader } from "../components/PanelHeader";
import { Button } from "../components/Button";
import { Spinner } from "../components/Spinner";
import { useDeviceAvailability } from "../hooks/useDeviceAvailability";
import { showAlert } from "../dialog";
import { usePalette } from "../theme";
import { majorMinor, projectCompat } from "../../version/versions";
import { Trans } from "react-i18next";
import { currentLanguage, t } from "../../i18n";

function fmtDate(iso: string): string {
  const d = new Date(iso);
  if (Number.isNaN(d.getTime()) || d.getTime() === 0) return "";
  const today = new Date();
  return d.toDateString() === today.toDateString()
    ? d.toLocaleTimeString(currentLanguage(), { hour: "2-digit", minute: "2-digit" })
    : d.toLocaleDateString(currentLanguage());
}

/** Drag payload: a project id. */
const DRAG_TYPE = "application/x-b2op-project";

async function open(id: string): Promise<void> {
  try {
    if (!(await useApp.getState().switchProject(id))) await showAlert(t("projects.openFailed"), t("projects.notAvailable"));
  } catch (e) {
    await showAlert(t("projects.openFailed"), (e as Error).message);
  }
}

/** Projects by where they live: this browser (or the guest session), then each opened folder. */
export function ProjectsTab() {
  const p = usePalette();
  const projects = useApp((s) => s.projects);
  const mfp = useApp((s) => s.mfp);
  const guest = useApp((s) => s.guest);
  const roots = useApp(useShallow((s) => s.folderRoots));
  const ops = useApp((s) => s.projectOps);
  const activeId = mfp.id;
  const { canDevice, deviceHint } = useDeviceAvailability();
  const fs = folderAccessSupported();
  // Drag a project onto a workspace: move (Ctrl / Alt: copy).
  const dragging = useRef<string | null>(null);
  const [dropRoot, setDropRoot] = useState<{ id: string; copy: boolean } | null>(null);
  // A click selects; double-click (or Enter) opens.
  const [selected, setSelected] = useState<string | null>(null);
  const openAndShow = (id: string) => {
    setSelected(null);
    void open(id).then(() => { if (useApp.getState().mfp.id === id) useApp.getState().openSidebarTab("explorer"); });
  };

  const globalItems: (MenuItem | false)[] = [
    { label: t("projects.new"), icon: <Plus size={13} />, onSelect: newProjectFlow },
    { label: t("projects.openWorkspace"), icon: <FolderTree size={13} />, disabled: !fs, hint: fs ? undefined : t("projects.chromeEdge"), onSelect: () => void openWorkspaceFlow() },
    { label: t("projects.openFolder"), icon: <Folder size={13} />, disabled: !fs, hint: fs ? undefined : t("projects.chromeEdge"), onSelect: () => void openFolderFlow() },
    { label: t("projects.importZip"), icon: <Import size={13} />, onSelect: importZipFlow },
    { label: t("projects.openFromHub"), icon: <HardDrive size={13} />, onSelect: () => void openFromHubFlow() },
    "separator",
    guest
      ? { label: t("settings.general.endGuest"), icon: <UserRound size={13} />, onSelect: () => void endGuestFlow() }
      : { label: t("settings.general.startGuest"), icon: <UserRound size={13} />, onSelect: () => void startGuestFlow() },
  ];

  const projectMenu = (e: React.MouseEvent, m: ProjectMeta) => {
    const src = m.source;
    const onDisk = isOnDisk(src);
    // Saved by a newer editor: anything that rewrites it in this version's format is off.
    const newer = !!m.version && projectCompat(m.version) === "newer";
    const off = newer ? { disabled: true, hint: t("projects.needsVersion", { version: majorMinor(m.version!) }) } : {};
    const workspaces = roots.filter((r) => r.kind === "workspace" && r.status === "ready" && !(src?.kind === "workspace" && src.rootId === r.id));
    openContextMenu(e, [
      { label: t("common.open"), icon: <FolderOpen size={13} />, disabled: m.id === activeId, onSelect: () => openAndShow(m.id) },
      { label: t("projects.uploadAll"), icon: <Upload size={13} />, disabled: !canDevice, hint: deviceHint, onSelect: () => uploadProject(m.id, "all"), ...off },
      { label: t("common.downloadZip"), icon: <Download size={13} />, onSelect: () => downloadProjectZip(m.id), ...off },
      "separator",
      { label: t("common.renameEllipsis"), icon: <Pencil size={13} />, onSelect: () => renameProjectFlow(m.id), ...off },
      { label: t("common.duplicate"), icon: <Copy size={13} />, onSelect: () => void useApp.getState().duplicateProject(m.id), ...off },
      onDisk && { label: guest ? t("projects.copyToGuest") : t("projects.copyToBrowser"), icon: <Monitor size={13} />, onSelect: () => void copyToBrowserFlow(m.id), ...off },
      ...workspaces.flatMap((w): MenuItem[] => [
        { label: t("projects.moveToWorkspace", { name: w.name }), icon: <ArrowRightToLine size={13} />, onSelect: () => void moveToWorkspaceFlow(m.id, w.id), ...off },
        { label: t("projects.copyToWorkspace", { name: w.name }), icon: <FolderTree size={13} />, onSelect: () => void moveToWorkspaceFlow(m.id, w.id, true), ...off },
      ]),
      { label: t("projects.saveToFolder"), icon: <Save size={13} />, disabled: !fs, hint: fs ? undefined : t("projects.chromeEdge"), onSelect: () => void saveToFolderFlow(m.id), ...off },
      "separator",
      src?.kind === "folder"
        ? { label: t("projects.removeFromList"), icon: <X size={13} />, onSelect: () => deleteProjectFlow(m.id) }
        : { label: src?.kind === "workspace" ? t("projects.deleteFolder") : t("common.deleteEllipsis"), icon: <Trash2 size={13} />, danger: true, onSelect: () => deleteProjectFlow(m.id) },
    ]);
  };

  // The open project's metadata is live; stored metadata only updates on save.
  const live = projects.map((m) => (m.id === activeId ? { ...m, title: mfp.title, fileCount: mfp.files.length, updatedAt: mfp.updatedAt } : m));
  const byTitle = (a: ProjectMeta, b: ProjectMeta) => a.title.localeCompare(b.title, undefined, { numeric: true });
  const home = live.filter((m) => !isOnDisk(m.source)).sort(byTitle);
  const inRoot = (r: RootInfo) => live.filter((m) => isOnDisk(m.source) && m.source.rootId === r.id).sort(byTitle);

  const row = (m: ProjectMeta, depth = 0) => {
    const active = m.id === activeId;
    const op = ops[m.id];
    const opTarget = op && roots.find((r) => r.id === op.rootId)?.name;
    return (
      <ListRow
        key={m.id}
        block bar active={active} padY={5} padX={10} depth={depth}
        title={t(roots.some((r) => r.kind === "workspace" && r.status === "ready") ? "projects.rowTitleDrag" : "projects.rowTitle", { path: `${projectRoot(m.title)}/` })}
        draggable={!op}
        style={{
          ...(op ? { opacity: 0.6 } : {}),
          // Selected (not open): outlined, so it reads differently from the open project's highlight.
          ...(selected === m.id && !active ? { background: p.hoverBg, boxShadow: `inset 0 0 0 1px ${p.accent}` } : {}),
        }}
        onDragStart={(e) => {
          dragging.current = m.id;
          e.dataTransfer.setData(DRAG_TYPE, m.id);
          e.dataTransfer.effectAllowed = "copyMove";
        }}
        onDragEnd={() => { dragging.current = null; setDropRoot(null); }}
        tabIndex={0}
        aria-selected={selected === m.id}
        onClick={() => setSelected(m.id)}
        onDoubleClick={() => openAndShow(m.id)}
        onKeyDown={(e) => { if (e.key === "Enter") { e.preventDefault(); openAndShow(m.id); } }}
        onContextMenu={(e) => { setSelected(m.id); projectMenu(e, m); }}
      >
        <RowLabel style={{ fontWeight: active ? 700 : 500, fontSize: 13, display: "flex", alignItems: "center", gap: 6 }}>
          {m.title}
          {op && <Spinner size={12} color={p.accent} label={op.kind === "copy" ? t("projects.copying") : t("projects.moving")} />}
        </RowLabel>
        <RowDetail>
          {op ? t(op.kind === "copy" ? "projects.copyingTo" : "projects.movingTo", { target: opTarget ?? t("projects.workspace") }) : m.fileCount < 0 ? (m.source?.kind === "workspace" ? m.source.dir + "/" : t("projects.folder")) : t("projects.fileCount", { count: m.fileCount })}
          {!op && fmtDate(m.updatedAt) && <> · {fmtDate(m.updatedAt)}</>}
          {!op && m.version && projectCompat(m.version) !== "same" && (
            <span title={t("projects.savedByVersion", { version: m.version })}> · v{majorMinor(m.version)}</span>
          )}
        </RowDetail>
      </ListRow>
    );
  };

  const section = (title: React.ReactNode, icon: React.ReactNode, actions: React.ReactNode, onMenu?: (e: React.MouseEvent) => void) => (
    <div
      onContextMenu={onMenu && ((e) => { e.stopPropagation(); onMenu(e); })}
      style={{ display: "flex", alignItems: "center", gap: 5, padding: "8px 8px 2px 10px", fontSize: 11, fontWeight: 700, letterSpacing: 0.4, textTransform: "uppercase", color: p.dimText }}
    >
      <span style={{ display: "inline-flex" }}>{icon}</span>
      <span style={{ flex: 1, minWidth: 0, overflow: "hidden", textOverflow: "ellipsis", whiteSpace: "nowrap" }}>{title}</span>
      {actions}
    </div>
  );

  /** Whether a drop of the dragged project on workspace `r` does anything (moving into its own workspace doesn't). */
  const dropAllowed = (r: RootInfo, copy: boolean) => {
    const src = projects.find((m) => m.id === dragging.current)?.source;
    return copy || !(src?.kind === "workspace" && src.rootId === r.id);
  };

  const dropHandlers = (r: RootInfo) => ({
    onDragOver: (e: React.DragEvent) => {
      if (!e.dataTransfer.types.includes(DRAG_TYPE)) return;
      const copy = e.ctrlKey || e.altKey;
      if (!dropAllowed(r, copy)) { e.dataTransfer.dropEffect = "none"; return; }
      e.preventDefault();
      e.dataTransfer.dropEffect = copy ? "copy" : "move";
      if (dropRoot?.id !== r.id || dropRoot.copy !== copy) setDropRoot({ id: r.id, copy });
    },
    onDragLeave: (e: React.DragEvent) => {
      // Leaving for a child element isn't leaving the section.
      if (e.currentTarget.contains(e.relatedTarget as Node | null)) return;
      setDropRoot((d) => (d?.id === r.id ? null : d));
    },
    onDrop: (e: React.DragEvent) => {
      e.preventDefault();
      setDropRoot(null);
      const id = e.dataTransfer.getData(DRAG_TYPE);
      const copy = e.ctrlKey || e.altKey;
      if (id && dropAllowed(r, copy)) void moveToWorkspaceFlow(id, r.id, copy);
    },
  });

  const rootMenu = (e: React.MouseEvent, r: RootInfo) => openContextMenu(e, [
    r.status === "permission" && { label: t("projects.reconnect"), icon: <Unplug size={13} />, onSelect: () => void useApp.getState().reconnectRoot(r.id) },
    r.kind === "workspace" && r.status === "ready" && { label: t("projects.newHere"), icon: <Plus size={13} />, onSelect: newProjectFlow },
    { label: t("common.refresh"), icon: <RefreshCw size={13} />, disabled: r.status !== "ready" && r.status !== "error", onSelect: () => void useApp.getState().refreshRoot(r.id) },
    "separator",
    { label: t("projects.forgetFolder"), icon: <X size={13} />, onSelect: () => void useApp.getState().forgetRoot(r.id) },
  ]);

  return (
    <div style={{ display: "flex", flexDirection: "column", flex: 1, minHeight: 0 }}>
      <PanelHeader title={t("sidebar.tabs.projects")}>
        <IconButton title={t("projects.new")} onClick={() => newProjectFlow()}><Plus size={15} /></IconButton>
        <IconButton title={t("common.moreActions")} onClick={(e) => openMenuAt(e.currentTarget, globalItems)}><Ellipsis size={15} /></IconButton>
      </PanelHeader>
      {guest && (
        <div style={{ margin: "6px 8px", padding: "6px 8px", borderRadius: 6, background: p.warnBg, border: `1px solid ${p.warnBorder}`, color: p.warnText, fontSize: 12, lineHeight: 1.4 }}>
          <Trans i18nKey="projects.guestBanner" />
          <div style={{ marginTop: 4 }}><Button size="xs" onClick={() => void endGuestFlow()}>{t("projects.endSession")}</Button></div>
        </div>
      )}
      <div style={{ flex: 1, overflowY: "auto", paddingBottom: 24 }} onContextMenu={(e) => openContextMenu(e, globalItems)}>
        {section(guest ? t("settings.general.guestSession") : t("projects.thisBrowser"), guest ? <UserRound size={12} /> : <Monitor size={12} />, null)}
        {home.map((m) => row(m))}

        {roots.map((r) => (
          <div
            key={r.id}
            {...(r.kind === "workspace" && r.status === "ready" ? dropHandlers(r) : {})}
            style={dropRoot?.id === r.id ? { outline: `2px dashed ${p.accent}`, outlineOffset: -2, borderRadius: 6, background: p.hoverBg } : undefined}
          >
            {section(
              <span title={r.kind === "workspace" ? t("projects.workspaceTitle") : t("projects.projectFolder")}>{r.name}</span>,
              r.kind === "workspace" ? <FolderTree size={12} /> : <Folder size={12} />,
              <>
                {(r.status === "loading" || Object.values(ops).some((o) => o.rootId === r.id)) && <Spinner size={12} color={p.accent} label={t("projects.writing")} />}
                <IconButton title={t("projects.folderActions")} onClick={(e) => rootMenu(e, r)}><Ellipsis size={13} /></IconButton>
              </>,
              (e) => rootMenu(e, r),
            )}
            {r.status === "permission" && (
              <div style={{ padding: "2px 10px 6px", fontSize: 12, color: p.dimText }}>
                {t("projects.needsPermission")}{" "}
                <Button size="xs" variant="primary" onClick={() => void useApp.getState().reconnectRoot(r.id)}>{t("projects.reconnect")}</Button>
              </div>
            )}
            {r.status === "loading" && <div style={{ padding: "2px 10px", fontSize: 12, color: p.dimText }}>{t("projects.reading")}</div>}
            {r.status === "error" && <div style={{ padding: "2px 10px", fontSize: 12, color: p.danger, overflowWrap: "anywhere" }}>{r.error}</div>}
            {r.status === "ready" && inRoot(r).length === 0 && (
              <div style={{ padding: "2px 10px", fontSize: 12, color: p.dimText }}>{r.kind === "workspace" ? t("projects.workspaceEmpty") : t("projects.folderEmpty")}</div>
            )}
            {inRoot(r).map((m) => row(m, 1))}
            {dropRoot?.id === r.id && (
              <div style={{ padding: "4px 10px 6px", fontSize: 12, color: p.accent, fontWeight: 600 }}>
                {dropRoot.copy ? t("projects.dropCopy") : t("projects.dropMove")}
              </div>
            )}
          </div>
        ))}

        {roots.length === 0 && (
          <div style={{ padding: "12px 10px", fontSize: 12, color: p.dimText, lineHeight: 1.5 }}>
            {fs
              ? <>{t("projects.keepInFolder")} <Button size="xs" onClick={() => void openWorkspaceFlow()}>{t("projects.openWorkspace")}</Button></>
              : t("projects.noFolderAccess")}
          </div>
        )}
      </div>
    </div>
  );
}
