import {
  ArrowUp, Copy, Download, FileInput, Folder, FolderInput, FolderPlus, Move, Pencil, Play, RefreshCw, Trash2, Upload,
} from "lucide-react";
import { useApp } from "../../state/store";
import type { DirEntry } from "../../device/protocol";
import { devJoin, devParent } from "../../project/paths";
import { runDevicePath, uploadWithProgress } from "../../run/deviceSync";
import { downloadBytes, pickFiles } from "../../utils/download";
import { openContextMenu, type MenuItem } from "../components/menuStore";
import { usePalette } from "../theme";
import { showConfirm, showPrompt } from "../dialog";
import {
  loadDeviceDirAsProject, loadDeviceFileIntoPickedProject, loadDeviceFileIntoProject, readDeviceFile,
} from "../actions";
import { EmptyNote } from "../components/EmptyNote";
import { IconButton } from "../components/IconButton";
import { InlineInput } from "../components/InlineInput";
import { ListRow, RowLabel } from "../components/ListRow";
import { useInlineRename } from "../hooks/useInlineRename";
import { Breadcrumbs } from "./Breadcrumbs";
import { DeviceFileIcon } from "./FileIcon";
import { fileKindByName } from "./fileKind";
import { useDeviceFiles } from "./useDeviceFiles";
import { t } from "../../i18n";

/** File browser of one device (Inspector → Files): its SD card, or flash on boards without one. */
export function DeviceFilesPanel({ deviceKey, active }: { deviceKey: string | null; active: boolean }) {
  const p = usePalette();
  const device = useApp((s) => (deviceKey ? s.devices[deviceKey]?.handle.files : undefined));
  const running = useApp((s) => (deviceKey ? !!s.devices[deviceKey]?.running : false));
  const projectId = useApp((s) => s.mfp.id);
  const projectTitle = useApp((s) => s.mfp.title);
  const appendConsole = useApp((s) => s.appendConsole);
  const { cwd, setCwd, entries, loading, error, busy, refresh, op, allowRoot, minRoot } = useDeviceFiles(deviceKey, active);
  const key = deviceKey ?? "";

  const rename = useInlineRename<{ name: string; value: string }>((r, value) => {
    if (!device || value === r.name) return;
    void op("rename", () => device.mv(devJoin(cwd, r.name), devJoin(cwd, value)));
  });

  const copyOrMove = async (kind: "copy" | "move", name: string) => {
    if (!device) return;
    const src = devJoin(cwd, name);
    const dst = await showPrompt(kind === "copy" ? t("deviceFiles.copyTo", { name }) : t("deviceFiles.moveTo", { name }), src, {
      confirmLabel: kind === "copy" ? t("deviceFiles.copy") : t("deviceFiles.move"),
      validate: (v) => (v.trim().startsWith("/") ? null : t("deviceFiles.absolutePath")),
    });
    if (!dst || dst === src) return;
    await op(kind, () => (kind === "copy" ? device.cp(src, dst) : device.mv(src, dst)));
  };

  const remove = async (e: DirEntry) => {
    if (!device) return;
    const path = devJoin(cwd, e.name);
    const ok = await showConfirm(t("deviceFiles.deleteTitle", { path }), e.isDir ? t("deviceFiles.deleteFolderBody") : t("deviceFiles.deleteFileBody"), { confirmLabel: t("common.delete"), danger: true });
    if (ok) await op("delete", () => device.rm(path));
  };

  const download = (name: string) => op("download", async () => {
    const bytes = await readDeviceFile(key, devJoin(cwd, name));
    downloadBytes(bytes, name);
  }, false);

  const uploadFromComputer = async () => {
    if (!device) return;
    const files = await pickFiles("");
    if (files.length === 0) return;
    await op("upload", async () => {
      const startedAt = Date.now();
      let i = 0;
      try {
        for (const file of files) {
          i++;
          const path = devJoin(cwd, file.name);
          const bytes = new Uint8Array(await file.arrayBuffer());
          await uploadWithProgress(key, path, bytes, t("deviceFiles.uploading", { name: file.name }), { allowRoot, fileIndex: i, fileCount: files.length, startedAt });
          appendConsole("info", `[${t("runs.log.uploadFile", { path, bytes: bytes.length })}]\n`, key);
        }
      } finally {
        useApp.getState().setTransfer(key, null);
      }
    });
  };

  const newFolder = async () => {
    if (!device) return;
    const name = await showPrompt(t("deviceFiles.newFolderTitle"), t("deviceFiles.newFolderDefault"), { validate: (v) => (v.trim() && !v.includes("/") ? null : t("deviceFiles.folderNameNoSlash")) });
    if (!name) return;
    await op("createFolder", async () => {
      try {
        await device.mkdir(devJoin(cwd, name));
      } catch (e) {
        if (/unknown kind/i.test((e as Error).message)) throw new Error(t("deviceFiles.noMkdir"));
        throw e;
      }
    });
  };

  const disabled = !device || busy || running;
  const hint = running ? t("hints.programRunning") : undefined;

  const backgroundItems: MenuItem[] = [
    { label: t("deviceFiles.uploadFromComputer"), icon: <Upload size={13} />, disabled, hint, onSelect: uploadFromComputer },
    { label: t("deviceFiles.newFolder"), icon: <FolderPlus size={13} />, disabled, hint, onSelect: newFolder },
    { label: t("deviceFiles.loadThisFolder"), icon: <FolderInput size={13} />, disabled, hint, onSelect: () => op("loadFolder", async () => { await loadDeviceDirAsProject(key, cwd); }, false) },
    "separator",
    { label: t("common.refresh"), icon: <RefreshCw size={13} />, disabled: !device || busy, onSelect: () => void refresh() },
  ];

  const entryMenu = (ev: React.MouseEvent, e: DirEntry) => {
    const path = devJoin(cwd, e.name);
    const common: MenuItem[] = [
      "separator",
      { label: t("common.rename"), icon: <Pencil size={13} />, disabled, hint, onSelect: () => rename.start({ name: e.name, value: e.name }) },
      { label: t("deviceFiles.copyToMenu"), icon: <Copy size={13} />, disabled, hint, onSelect: () => copyOrMove("copy", e.name) },
      { label: t("deviceFiles.moveToMenu"), icon: <Move size={13} />, disabled, hint, onSelect: () => copyOrMove("move", e.name) },
      "separator",
      { label: t("common.delete"), icon: <Trash2 size={13} />, danger: true, disabled, hint, onSelect: () => remove(e) },
    ];
    if (e.isDir) {
      openContextMenu(ev, [
        { label: t("common.open"), icon: <Folder size={13} />, onSelect: () => setCwd(path) },
        { label: t("deviceFiles.loadAsProject"), icon: <FolderInput size={13} />, disabled, hint, onSelect: () => op("loadFolder", async () => { await loadDeviceDirAsProject(key, path); }, false) },
        ...common,
      ]);
    } else {
      openContextMenu(ev, [
        { label: t("deviceFiles.loadInto", { project: projectTitle }), icon: <FileInput size={13} />, disabled, hint, onSelect: () => op("loadFile", () => loadDeviceFileIntoProject(key, path, projectId), false) },
        { label: t("deviceFiles.loadIntoPicked"), icon: <FileInput size={13} />, disabled, hint, onSelect: () => op("loadFile", () => loadDeviceFileIntoPickedProject(key, path), false) },
        { label: t("common.run"), icon: <Play size={13} />, disabled, hint, onSelect: () => runDevicePath(key, path) },
        { label: t("deviceFiles.download"), icon: <Download size={13} />, disabled, hint, onSelect: () => download(e.name) },
        ...common,
      ]);
    }
  };

  if (!device) {
    return <EmptyNote>{deviceKey ? t("deviceFiles.noStorage") : t("deviceFiles.connectHub")}</EmptyNote>;
  }

  return (
    <div style={{ display: "flex", flexDirection: "column", flex: 1, minHeight: 0 }}>
      <div style={{ display: "flex", alignItems: "center", gap: 2, padding: "0 6px" }}>
        <div style={{ flex: 1, minWidth: 0 }}>
          <Breadcrumbs cwd={cwd} allowRoot={allowRoot} disabled={busy} onNavigate={setCwd} />
        </div>
        <IconButton title={t("deviceFiles.up")} disabled={cwd === minRoot || cwd === "/" || busy} onClick={() => setCwd(devParent(cwd))}><ArrowUp size={14} /></IconButton>
        <IconButton title={t("common.refresh")} disabled={busy || loading} onClick={() => void refresh()}><RefreshCw size={14} /></IconButton>
      </div>
      {error && <div style={{ padding: "6px 10px", color: p.danger, fontSize: 12, overflowWrap: "anywhere" }}>{error}</div>}
      <div
        style={{ flex: 1, overflowY: "auto", paddingBottom: 24, opacity: busy ? 0.6 : 1 }}
        onContextMenu={(e) => openContextMenu(e, backgroundItems)}
      >
        {loading && entries.length === 0 && <EmptyNote>{t("common.loading")}</EmptyNote>}
        {!loading && !error && entries.length === 0 && <EmptyNote>{t("deviceFiles.empty")}</EmptyNote>}
        {entries.map((e) => {
          const isRenaming = rename.renaming?.name === e.name;
          return (
            <ListRow
              key={e.name}
              title={e.isDir ? devJoin(cwd, e.name) : `${devJoin(cwd, e.name)} · ${t(fileKindByName(e.name).label)}`}
              padX={10} gap={6}
              onClick={() => { if (e.isDir) setCwd(devJoin(cwd, e.name)); }}
              onDoubleClick={() => { if (!e.isDir && !disabled) void op("loadFile", () => loadDeviceFileIntoProject(key, devJoin(cwd, e.name), projectId), false); }}
              onContextMenu={(ev) => entryMenu(ev, e)}
            >
              <DeviceFileIcon name={e.name} isDir={e.isDir} />
              {isRenaming && rename.inputProps
                ? <InlineInput {...rename.inputProps} />
                : <RowLabel style={{ fontWeight: e.isDir ? 600 : 400 }}>{e.name}</RowLabel>}
            </ListRow>
          );
        })}
      </div>
      <div style={{ padding: "4px 10px", borderTop: `1px solid ${p.border}`, fontSize: 11, color: p.dimText }}>
        {t("deviceFiles.footer")}
      </div>
    </div>
  );
}

