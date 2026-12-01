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

/** SD card browser of one device (Inspector → Files). */
export function DeviceFilesPanel({ deviceKey, active }: { deviceKey: string | null; active: boolean }) {
  const p = usePalette();
  const device = useApp((s) => (deviceKey ? s.devices[deviceKey]?.handle.files : undefined));
  const running = useApp((s) => (deviceKey ? !!s.devices[deviceKey]?.running : false));
  const allowRoot = useApp((s) => s.editorSettings.allowRoot);
  const projectId = useApp((s) => s.mfp.id);
  const projectTitle = useApp((s) => s.mfp.title);
  const appendConsole = useApp((s) => s.appendConsole);
  const { cwd, setCwd, entries, loading, error, busy, refresh, op, minRoot } = useDeviceFiles(deviceKey, active);
  const key = deviceKey ?? "";

  const rename = useInlineRename<{ name: string; value: string }>((r, value) => {
    if (!device || value === r.name) return;
    void op("rename", () => device.mv(devJoin(cwd, r.name), devJoin(cwd, value)));
  });

  const copyOrMove = async (kind: "copy" | "move", name: string) => {
    if (!device) return;
    const src = devJoin(cwd, name);
    const dst = await showPrompt(kind === "copy" ? `Copy "${name}" to` : `Move "${name}" to`, src, {
      confirmLabel: kind === "copy" ? "Copy" : "Move",
      validate: (v) => (v.trim().startsWith("/") ? null : "Enter an absolute path, e.g. /sd/folder/file.py"),
    });
    if (!dst || dst === src) return;
    await op(kind, () => (kind === "copy" ? device.cp(src, dst) : device.mv(src, dst)));
  };

  const remove = async (e: DirEntry) => {
    if (!device) return;
    const path = devJoin(cwd, e.name);
    const ok = await showConfirm(`Delete "${path}"?`, `This deletes the ${e.isDir ? "folder" : "file"} from the hub's SD card. This can't be undone.`, { confirmLabel: "Delete", danger: true });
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
          await uploadWithProgress(key, path, bytes, `Uploading ${file.name}…`, { allowRoot, fileIndex: i, fileCount: files.length, startedAt });
          appendConsole("info", `[upload → ${path} (${bytes.length}B)]\n`, key);
        }
      } finally {
        useApp.getState().setTransfer(key, null);
      }
    });
  };

  const newFolder = async () => {
    if (!device) return;
    const name = await showPrompt("New folder", "folder", { validate: (v) => (v.trim() && !v.includes("/") ? null : "Enter a folder name without slashes.") });
    if (!name) return;
    await op("create folder", async () => {
      try {
        await device.mkdir(devJoin(cwd, name));
      } catch (e) {
        if (/unknown kind/i.test((e as Error).message)) throw new Error("The hub firmware doesn't support creating folders (MKDIR). Update the firmware.");
        throw e;
      }
    });
  };

  const disabled = !device || busy || running;
  const hint = running ? "program running" : undefined;

  const backgroundItems: MenuItem[] = [
    { label: "Upload files from computer…", icon: <Upload size={13} />, disabled, hint, onSelect: uploadFromComputer },
    { label: "New folder…", icon: <FolderPlus size={13} />, disabled, hint, onSelect: newFolder },
    { label: "Load this folder as project", icon: <FolderInput size={13} />, disabled, hint, onSelect: () => op("load folder", async () => { await loadDeviceDirAsProject(key, cwd); }, false) },
    "separator",
    { label: "Refresh", icon: <RefreshCw size={13} />, disabled: !device || busy, onSelect: () => void refresh() },
  ];

  const entryMenu = (ev: React.MouseEvent, e: DirEntry) => {
    const path = devJoin(cwd, e.name);
    const common: MenuItem[] = [
      "separator",
      { label: "Rename", icon: <Pencil size={13} />, disabled, hint, onSelect: () => rename.start({ name: e.name, value: e.name }) },
      { label: "Copy to…", icon: <Copy size={13} />, disabled, hint, onSelect: () => copyOrMove("copy", e.name) },
      { label: "Move to…", icon: <Move size={13} />, disabled, hint, onSelect: () => copyOrMove("move", e.name) },
      "separator",
      { label: "Delete", icon: <Trash2 size={13} />, danger: true, disabled, hint, onSelect: () => remove(e) },
    ];
    if (e.isDir) {
      openContextMenu(ev, [
        { label: "Open", icon: <Folder size={13} />, onSelect: () => setCwd(path) },
        { label: "Load as project", icon: <FolderInput size={13} />, disabled, hint, onSelect: () => op("load folder", async () => { await loadDeviceDirAsProject(key, path); }, false) },
        ...common,
      ]);
    } else {
      openContextMenu(ev, [
        { label: `Load into "${projectTitle}"`, icon: <FileInput size={13} />, disabled, hint, onSelect: () => op("load file", () => loadDeviceFileIntoProject(key, path, projectId), false) },
        { label: "Load into project…", icon: <FileInput size={13} />, disabled, hint, onSelect: () => op("load file", () => loadDeviceFileIntoPickedProject(key, path), false) },
        { label: "Run", icon: <Play size={13} />, disabled, hint, onSelect: () => runDevicePath(key, path) },
        { label: "Download to computer", icon: <Download size={13} />, disabled, hint, onSelect: () => download(e.name) },
        ...common,
      ]);
    }
  };

  if (!device) {
    return <EmptyNote>{deviceKey ? "This device has no file storage." : "Connect a hub to browse its SD card."}</EmptyNote>;
  }

  return (
    <div style={{ display: "flex", flexDirection: "column", flex: 1, minHeight: 0 }}>
      <div style={{ display: "flex", alignItems: "center", gap: 2, padding: "0 6px" }}>
        <div style={{ flex: 1, minWidth: 0 }}>
          <Breadcrumbs cwd={cwd} allowRoot={allowRoot} disabled={busy} onNavigate={setCwd} />
        </div>
        <IconButton title="Up" disabled={cwd === minRoot || cwd === "/" || busy} onClick={() => setCwd(devParent(cwd))}><ArrowUp size={14} /></IconButton>
        <IconButton title="Refresh" disabled={busy || loading} onClick={() => void refresh()}><RefreshCw size={14} /></IconButton>
      </div>
      {error && <div style={{ padding: "6px 10px", color: p.danger, fontSize: 12, overflowWrap: "anywhere" }}>{error}</div>}
      <div
        style={{ flex: 1, overflowY: "auto", paddingBottom: 24, opacity: busy ? 0.6 : 1 }}
        onContextMenu={(e) => openContextMenu(e, backgroundItems)}
      >
        {loading && entries.length === 0 && <EmptyNote>Loading…</EmptyNote>}
        {!loading && !error && entries.length === 0 && <EmptyNote>Empty folder. Right-click to upload files or create a folder.</EmptyNote>}
        {entries.map((e) => {
          const isRenaming = rename.renaming?.name === e.name;
          return (
            <ListRow
              key={e.name}
              title={e.isDir ? devJoin(cwd, e.name) : `${devJoin(cwd, e.name)} · ${fileKindByName(e.name).label}`}
              padX={10} gap={6}
              onClick={() => { if (e.isDir) setCwd(devJoin(cwd, e.name)); }}
              onDoubleClick={() => { if (!e.isDir && !disabled) void op("load file", () => loadDeviceFileIntoProject(key, devJoin(cwd, e.name), projectId), false); }}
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
        Double-click a file to load it into the open project · right-click for more
      </div>
    </div>
  );
}

