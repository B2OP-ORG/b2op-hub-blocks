import { ChevronDown, Cpu, Play, RotateCw, Square, Upload, Users, Zap } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { anyRunning, deviceLabel, useApp } from "../../state/store";
import {
  reloadProject, runOnAllDevices, runOnDevice, runProject, runProjectFile, stopProject, uploadFile,
  uploadProject, uploadTargets,
} from "../../run/deviceSync";
import { boundConnected, defaultDevice, runnableKeys } from "../../run/runPlan";
import { openMenuAt, type MenuItem } from "../components/menuStore";
import { runOnItems } from "../actions/devices";
import { usePalette } from "../theme";
import { t as tr } from "../../i18n";

/**
 * Right end of the tab bar: Run (▾ more targets) · Reload · Stop · Upload, and
 * which device(s) Run uses. Marked data-autoreload-ignore so clicking here
 * doesn't count as leaving the editor.
 */
export function RunToolbar() {
  const p = usePalette();
  const mfp = useApp((s) => s.mfp);
  const activeFile = useApp((s) => s.mfp.files.find((f) => f.id === s.activeFileId));
  const connected = useApp((s) => s.deviceOrder.length > 0);
  // Re-render when sessions / bindings change (targets are derived from both).
  const hasBound = useApp((s) => { void s.devices; return boundConnected(s.mfp).length > 0; });
  const target = useApp(useShallow((s) => {
    void s.devices; void s.activeDeviceKey;
    const connected = boundConnected(s.mfp).length;
    if (connected) return [tr("run.hubCount", { count: connected }), tr("run.hubsConnected", { connected, total: s.mfp.hubs.length })];
    const k = defaultDevice();
    return [k ? deviceLabel(s, k) : s.deviceOrder.length ? tr("run.pickHub") : tr("run.noHub"), k ? tr("run.targetActive") : tr("run.targetPick")];
  }));
  const running = useApp(anyRunning);
  const liveMode = useApp((s) => s.mfp.settings.liveMode);
  const busy = useApp((s) => s.deviceOrder.some((k) => !!s.devices[k]?.transfer));
  // Run's own target(s) (connected bound hubs / active hub) already run the program:
  // Run then offers the idle hubs instead of starting it again.
  const targetRunning = useApp((s) => {
    void s.devices; void s.mfp.hubs; void s.activeDeviceKey;
    return uploadTargets(s.mfp).some((k) => s.devices[k]?.running);
  });
  const idleHubs = useApp((s) => s.deviceOrder.filter((k) => s.devices[k]?.handle.program && !s.devices[k].running).length);
  const runDisabled = busy || (targetRunning && idleHubs === 0);

  const btn = (color: string): React.CSSProperties => ({
    display: "inline-flex", alignItems: "center", gap: 4, height: 22, padding: "0 7px", borderRadius: 4,
    border: `1px solid ${p.border}`, background: p.surface, color, cursor: "pointer", fontSize: 12, fontWeight: 600,
  });
  const green = p.dark ? "#86efac" : "#15803d";
  const red = p.dark ? "#fca5a5" : "#b91c1c";
  const indigo = p.dark ? "#a5b4fc" : "#4338ca";

  const runMenu = (el: HTMLElement) => {
    const items: (MenuItem | false)[] = [
      { label: hasBound ? tr("run.runAllHubs") : tr("run.runMain"), icon: <Play size={13} />, disabled: targetRunning, hint: targetRunning ? tr("run.runningHint") : undefined, onSelect: () => void runProject() },
      ...runOnItems((k) => void runOnDevice(k)),
      runnableKeys().length > 1 && { label: tr("run.runOnAll"), icon: <Play size={13} />, onSelect: () => void runOnAllDevices() },
      "separator",
      ...(activeFile ? runOnItems((k) => void runProjectFile(activeFile.id, k), (n) => tr("run.runFileOn", { file: activeFile.name, device: n })) : []),
      "separator",
      { label: tr("explorer.hubsBoard"), icon: <Users size={13} />, onSelect: () => useApp.getState().setShowHubs(true) },
    ];
    openMenuAt(el, items);
  };

  const uploadMenu = (el: HTMLElement) => {
    const st = useApp.getState();
    openMenuAt(el, [
      { label: tr("explorer.uploadChanged"), icon: <Upload size={13} />, onSelect: () => void uploadProject(mfp.id, "changed") },
      { label: tr("explorer.uploadAll"), icon: <Upload size={13} />, onSelect: () => void uploadProject(mfp.id, "all") },
      activeFile && { label: tr("run.uploadFile", { file: activeFile.name }), icon: <Upload size={13} />, onSelect: () => void uploadFile(activeFile.id) },
      "separator",
      ...st.deviceOrder.filter((k) => st.devices[k]?.handle.files).map((k) => ({
        label: tr("run.uploadAllTo", { device: deviceLabel(st, k) }), icon: <Cpu size={13} />, disabled: !!st.devices[k]?.transfer,
        onSelect: () => void uploadProject(mfp.id, "all", [k]),
      })),
    ]);
  };

  const uploadTo = connected ? uploadTargets(mfp).map((k) => deviceLabel(useApp.getState(), k)).join(", ") : "";

  return (
    <div data-autoreload-ignore style={{ display: "flex", alignItems: "center", gap: 4, padding: "0 6px", flexShrink: 0, alignSelf: "center" }}>
      <span
        role="button" tabIndex={0}
        title={tr("run.targetTitle", { target: target[1] })}
        onClick={() => useApp.getState().openSidebarTab("devices")}
        style={{ display: "inline-flex", alignItems: "center", gap: 4, fontSize: 11, color: p.dimText, cursor: "pointer", maxWidth: 140, overflow: "hidden", whiteSpace: "nowrap", textOverflow: "ellipsis" }}
      >
        <Cpu size={12} />{target[0]}
      </span>
      <button type="button" aria-pressed={liveMode}
        title={liveMode ? tr("run.liveOnTitle") : tr("run.liveOffTitle")}
        onClick={() => useApp.getState().updateSettings({ liveMode: !liveMode })}
        style={{
          ...btn(liveMode ? (p.dark ? "#fcd34d" : "#78350f") : p.dimText),
          background: liveMode ? (p.dark ? "#3c2a05" : "#fde68a") : p.surface,
          borderColor: liveMode ? (p.dark ? "#92400e" : "#f59e0b") : p.border,
        }}
      >
        <Zap size={12} /> {tr("run.liveMode")}
      </button>
      <span style={{ display: "inline-flex" }}>
        <button type="button" style={{ ...btn(green), borderRadius: "4px 0 0 4px", opacity: runDisabled ? 0.45 : 1, cursor: runDisabled ? "default" : "pointer" }} disabled={runDisabled}
          title={runDisabled && targetRunning ? tr("run.alreadyRunning")
            : targetRunning ? tr("run.alreadyRunningHere")
            : liveMode ? tr("run.runLiveTitle")
            : hasBound ? tr("run.runHubsTitle") : tr("run.runMainTitle")}
          onClick={(e) => (targetRunning ? runMenu(e.currentTarget) : void runProject())}
          onContextMenu={(e) => { e.preventDefault(); runMenu(e.currentTarget); }}
        >
          <Play size={12} /> {tr("common.run")}
        </button>
        <button type="button" style={{ ...btn(green), borderLeft: "none", borderRadius: "0 4px 4px 0", padding: "0 3px" }} title={tr("run.moreTargets")}
          onClick={(e) => runMenu(e.currentTarget)}>
          <ChevronDown size={12} />
        </button>
      </span>
      {running && (
        <button type="button" style={btn(p.text)} disabled={busy} title={tr("run.reloadTitle")}
          onClick={() => void reloadProject()}>
          <RotateCw size={12} />
        </button>
      )}
      <button type="button" style={{ ...btn(red), opacity: running ? 1 : 0.45, cursor: running ? "pointer" : "default" }} disabled={!running}
        title={running ? tr("run.stopTitle") : tr("run.notRunning")}
        onClick={() => void stopProject()}>
        <Square size={12} />
      </button>
      <button type="button" style={{ ...btn(indigo), opacity: busy ? 0.5 : 1 }} disabled={busy}
        title={uploadTo ? tr("run.uploadToTitle", { device: uploadTo }) : tr("run.uploadTitle")}
        onClick={() => void uploadProject(mfp.id, "changed")}
        onContextMenu={(e) => { e.preventDefault(); uploadMenu(e.currentTarget); }}
      >
        <Upload size={12} />
      </button>
    </div>
  );
}
