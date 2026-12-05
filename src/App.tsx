import { lazy, Suspense, useEffect, useRef, useState } from "react";
import { TabBar } from "./ui/workspace/TabBar";
import { Sidebar } from "./ui/sidebar/Sidebar";
import { ErrorBoundary } from "./ui/components/ErrorBoundary";
import { Workspace } from "./ui/workspace/Workspace";
import { SettingsModal } from "./ui/settings/SettingsModal";
import { FirmwareUpdatePrompt } from "./ui/firmware/FirmwareUpdatePrompt";
import { ContextMenuHost } from "./ui/components/ContextMenu";
import { DialogHost, showAlert, showChoice, showList } from "./ui/dialog";
import { setSaveErrorHandler } from "./project/backends/repo";
import { TransferOverlay } from "./ui/workspace/TransferOverlay";
import { useApp } from "./state/store";
import { downloadProjectZip } from "./ui/actions";
import { loadProject, loadWorkspace, metaOf, referencedAssetHashes, saveProject, type LoadedWorkspace } from "./project/storage";
import { newMultiFileProject } from "./project/format";
import { projectCompat } from "./version/versions";
import { installProjectVersionGate } from "./ui/version/projectGate";
import { gcAssets } from "./project/assets";
import { useApplyPaletteVars, usePalette } from "./ui/theme";
import { startRemoteSync } from "./remote/sync";
import { startRemoteSession } from "./remote/session";
import { startAutoReload } from "./run/autoReload";
import { setReplaceRootConfirm, setSyncAlertHandler } from "./run/deviceSync";
import { confirmReplaceRoot } from "./ui/actions/device";
import { setRunPlanUi } from "./run/runPlan";
import { RolesDialog } from "./ui/run/RolesDialog";
import "./ui/remote/actions"; // registers the block toolbox "Create remote name…" handler
import { startSceneSync } from "./scene/sync";
import "./ui/scene/actions"; // registers the block toolbox "Create scene…" handler
import { checkForNewVersion } from "./ui/version/versionActions";

const FirmwareUpdatePage = lazy(() => import("./ui/firmware/FirmwareUpdatePage").then((m) => ({ default: m.FirmwareUpdatePage })));

const SUPPRESS_KEY = "b2op.suppressFwUpdates";

startRemoteSync();
startRemoteSession();
startSceneSync();
startAutoReload();
void checkForNewVersion();
setSyncAlertHandler(showAlert);
setReplaceRootConfirm(confirmReplaceRoot);
setRunPlanUi(async ({ title, body, choices, remember }) => {
  const key = await showList(title, choices.map((c) => ({ value: c.key, label: c.label })), body);
  return key ? { key, remember } : null;
}, showAlert);
// Sweep image blobs no stored project uses any more (deleted files / projects).
setTimeout(() => {
  const keep = referencedAssetHashes(useApp.getState().projects.map((m) => useApp.getState().getProject(m.id)).filter((p) => !!p));
  gcAssets(keep).catch(() => { /* IndexedDB unavailable */ });
}, 5000);

installProjectVersionGate();

/**
 * The last open project is from another editor version: start on the most
 * recently changed project of this version (or a new one) and ask about it
 * once the app is up.
 */
function compatibleStart(loaded: LoadedWorkspace): LoadedWorkspace {
  if (projectCompat(loaded.active.version) === "same") return loaded;
  const asked = loaded.active.id;
  setTimeout(() => void useApp.getState().switchProject(asked), 0);
  const byRecent = [...loaded.projects].sort((a, b) => b.updatedAt.localeCompare(a.updatedAt));
  for (const m of byRecent) {
    if (m.id === asked) continue;
    const p = loadProject(m.id);
    if (p && projectCompat(p.version) === "same") return { projects: loaded.projects, active: p };
  }
  const fresh = newMultiFileProject("My project");
  saveProject(fresh);
  return { projects: [...loaded.projects, metaOf(fresh)], active: fresh };
}

// Restore projects before the first render so nothing flashes the default project.
// (A guest session starts with an empty in-memory project instead.)
(() => {
  if (useApp.getState().guest) return;
  const stored = loadWorkspace();
  const loaded = stored && compatibleStart(stored);
  if (loaded) {
    const mfp = loaded.active;
    const ids = new Set(mfp.files.map((f) => f.id));
    const openFileIds = mfp.openFileIds.filter((id) => ids.has(id));
    const activeFileId = ids.has(mfp.activeFileId) ? mfp.activeFileId : (openFileIds[0] ?? "");
    useApp.setState({ projects: loaded.projects, mfp, openFileIds, activeFileId });
    // Recompute the derived editor state via a no-op open.
    if (activeFileId) useApp.getState().openFile(activeFileId);
    else useApp.getState().closeAllFiles();
  } else {
    useApp.getState().persist();
  }
})();
// Folders on disk opened before (listed when the browser still allows access).
void useApp.getState().restoreRoots();
setSaveErrorHandler((title, err) => {
  useApp.getState().appendConsole("err", `[save failed: ${title}: ${err.message}]\n`);
  void showAlert(`Couldn't save "${title}"`, `${err.message} Your changes are still in the editor; reconnect the folder in the Projects tab, or download the project as .zip.`);
});

export default function App() {
  const showSettings = useApp((s) => s.showSettings);
  const setShowSettings = useApp((s) => s.setShowSettings);
  const showRoles = useApp((s) => s.showRoles);
  const firmwarePage = useApp((s) => s.firmwarePage);
  const openFirmwarePage = useApp((s) => s.openFirmwarePage);
  /** Device whose firmware-update prompt is shown. */
  const [fwPrompt, setFwPrompt] = useState<string | null>(null);
  const prompted = useRef(new Set<string>());
  const fwDevice = useApp((s) => (fwPrompt ? s.devices[fwPrompt] : undefined));
  const project = useApp((s) => s.project);
  const activeFileId = useApp((s) => s.activeFileId);
  const projectId = useApp((s) => s.mfp.id);
  const editorEpoch = useApp((s) => s.editorEpoch);
  const devices = useApp((s) => s.devices);
  const p = usePalette();
  useApplyPaletteVars();

  // Autosave the active project when it changed (every 2s, on hide and on unload).
  useEffect(() => {
    let last = useApp.getState().mfp;
    let lastOpen = useApp.getState().openFileIds;
    let lastActive = useApp.getState().activeFileId;
    const save = () => {
      const s = useApp.getState();
      if (s.mfp === last && s.openFileIds === lastOpen && s.activeFileId === lastActive) return;
      s.persist();
      last = useApp.getState().mfp;
      lastOpen = s.openFileIds;
      lastActive = s.activeFileId;
    };
    const id = setInterval(save, 2000);
    const onHide = () => { if (document.visibilityState === "hidden") save(); };
    const onUnload = (e: BeforeUnloadEvent) => {
      save();
      // A guest session's projects are gone with the tab: ask first.
      if (useApp.getState().guest) e.preventDefault();
    };
    // Back in the window: notice edits made to the open folder project outside the editor.
    let checking = false;
    const onFocus = async () => {
      if (checking) return;
      checking = true;
      try {
        const r = await useApp.getState().checkDiskChanges();
        if (r === "reloaded") useApp.getState().appendConsole("info", "[project reloaded: its files changed on disk]\n");
        if (r === "conflict") {
          const c = await showChoice("Files changed on disk", "The open project's folder was changed outside the editor, and the editor has changes that aren't saved yet.", [
            { value: "keep", label: "Keep the editor's version" },
            { value: "reload", label: "Reload from disk", kind: "primary" },
          ], "keep");
          if (c === "reload") await useApp.getState().reloadFromDisk();
          else useApp.getState().overwriteDisk();
        }
      } finally {
        checking = false;
      }
    };
    window.addEventListener("beforeunload", onUnload);
    window.addEventListener("focus", onFocus);
    document.addEventListener("visibilitychange", onHide);
    return () => {
      clearInterval(id);
      window.removeEventListener("beforeunload", onUnload);
      window.removeEventListener("focus", onFocus);
      document.removeEventListener("visibilitychange", onHide);
    };
  }, []);

  // Ctrl/Cmd+S downloads the active project as a .zip (instead of the browser's "Save page").
  useEffect(() => {
    const onKey = (e: KeyboardEvent) => {
      if (!(e.ctrlKey || e.metaKey) || e.shiftKey || e.altKey || e.key.toLowerCase() !== "s") return;
      e.preventDefault();
      e.stopPropagation();
      if (e.repeat) return;
      downloadProjectZip(useApp.getState().mfp.id);
    };
    window.addEventListener("keydown", onKey, true);
    return () => window.removeEventListener("keydown", onKey, true);
  }, []);

  // Offer a firmware update once per device connect (unless turned off).
  useEffect(() => {
    for (const k of [...prompted.current]) if (!devices[k]) prompted.current.delete(k);
    if (fwPrompt || localStorage.getItem(SUPPRESS_KEY) === "true") return;
    const next = Object.values(devices).find((d) => d.latestFw && !prompted.current.has(d.key));
    if (!next) return;
    prompted.current.add(next.key);
    setFwPrompt(next.key);
  }, [devices, fwPrompt]);

  return (
    <ErrorBoundary>
      <div style={{ display: "flex", flexDirection: "column", height: "100%", width: "100%", overflow: "hidden", background: p.appBg, color: p.text, colorScheme: p.dark ? "dark" : "light" }}>
        <div style={{ flex: 1, minHeight: 0, display: "flex", overflow: "hidden" }}>
          <SidebarSlot />
          <div style={{ flex: 1, minWidth: 0, display: "flex", flexDirection: "column", overflow: "hidden", order: 1 }}>
            <TabBar />
            <div style={{ flex: 1, minHeight: 0 }}>
              <ErrorBoundary>
                <Workspace key={projectId + ":" + activeFileId + ":" + project.type + ":" + editorEpoch} />
              </ErrorBoundary>
            </div>
          </div>
        </div>
        {showSettings && <SettingsModal onClose={() => setShowSettings(false)} />}
        {showRoles && <RolesDialog onClose={() => useApp.getState().setShowRoles(false)} />}
        {fwDevice?.latestFw && (
          <FirmwareUpdatePrompt
            boardName={fwDevice.handle.identity.model.name}
            boardVersion={fwDevice.handle.identity.model.version}
            currentFw={fwDevice.handle.identity.model.fw}
            latestFw={fwDevice.latestFw}
            onUpdate={() => {
              const m = fwDevice.handle.identity.model;
              setFwPrompt(null);
              openFirmwarePage({ boardName: m.name, boardVersion: m.version });
            }}
            onDismiss={(doNotShowAgain) => {
              if (doNotShowAgain) {
                localStorage.setItem(SUPPRESS_KEY, "true");
              }
              setFwPrompt(null);
            }}
          />
        )}
        {firmwarePage && (
          <Suspense fallback={null}>
            <FirmwareUpdatePage boardName={firmwarePage.boardName} boardVersion={firmwarePage.boardVersion} onBack={() => openFirmwarePage(null)} />
          </Suspense>
        )}
        <TransferOverlay />
        <DialogHost />
        <ContextMenuHost />
      </div>
    </ErrorBoundary>
  );
}

/** Sidebar placed before or after the editor column per settings. */
function SidebarSlot() {
  const side = useApp((s) => s.editorSettings.sidebar.side);
  return (
    <div style={{ display: "flex", minHeight: 0, order: side === "left" ? 0 : 2 }}>
      <ErrorBoundary>
        <Sidebar />
      </ErrorBoundary>
    </div>
  );
}
