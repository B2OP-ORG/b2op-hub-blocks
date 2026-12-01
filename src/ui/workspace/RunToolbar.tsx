import { ChevronDown, Cpu, Play, RotateCw, Square, Upload, Users } from "lucide-react";
import { useShallow } from "zustand/react/shallow";
import { anyRunning, deviceLabel, useApp } from "../../state/store";
import {
  reloadProject, runOnAllDevices, runOnDevice, runProject, runProjectFile, stopProject, uploadFile,
  uploadProject, uploadTargets,
} from "../../run/deviceSync";
import { boundDevice, defaultDevice, runnableKeys } from "../../run/runPlan";
import { openMenuAt, type MenuItem } from "../components/menuStore";
import { runOnItems } from "../actions/devices";
import { usePalette } from "../theme";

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
  const target = useApp(useShallow((s) => {
    void s.devices; void s.roleBindings; void s.activeDeviceKey;
    if (s.mfp.targets.length) {
      const bound = s.mfp.targets.map((t) => boundDevice(s.mfp.id, t)).filter(Boolean).length;
      return [`${s.mfp.targets.length} role${s.mfp.targets.length === 1 ? "" : "s"}`, `${bound}/${s.mfp.targets.length} hubs bound`];
    }
    const k = defaultDevice();
    return [k ? deviceLabel(s, k) : s.deviceOrder.length ? "pick a hub" : "no hub", k ? "Run target (active device)" : "Click a hub in the Devices tab to make it active"];
  }));
  const running = useApp(anyRunning);
  const busy = useApp((s) => s.deviceOrder.some((k) => !!s.devices[k]?.transfer));
  // Run's own target(s) (bound role hubs / active hub) already run the program:
  // Run then offers the idle hubs instead of starting it again.
  const targetRunning = useApp((s) => {
    void s.devices; void s.roleBindings; void s.activeDeviceKey;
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
      { label: mfp.targets.length ? "Run all roles" : "Run main.py", icon: <Play size={13} />, disabled: targetRunning, hint: targetRunning ? "running" : undefined, onSelect: () => void runProject() },
      ...runOnItems((k) => void runOnDevice(k)),
      runnableKeys().length > 1 && { label: "Run on all connected hubs", icon: <Play size={13} />, onSelect: () => void runOnAllDevices() },
      "separator",
      ...(activeFile ? runOnItems((k) => void runProjectFile(activeFile.id, k), (n) => `Run ${activeFile.name} on ${n}`) : []),
      "separator",
      { label: "Configure roles…", icon: <Users size={13} />, onSelect: () => useApp.getState().setShowRoles(true) },
    ];
    openMenuAt(el, items);
  };

  const uploadMenu = (el: HTMLElement) => {
    const st = useApp.getState();
    openMenuAt(el, [
      { label: "Upload changed files", icon: <Upload size={13} />, onSelect: () => void uploadProject(mfp.id, "changed") },
      { label: "Upload all files", icon: <Upload size={13} />, onSelect: () => void uploadProject(mfp.id, "all") },
      activeFile && { label: `Upload ${activeFile.name}`, icon: <Upload size={13} />, onSelect: () => void uploadFile(activeFile.id) },
      "separator",
      ...st.deviceOrder.filter((k) => st.devices[k]?.handle.files).map((k) => ({
        label: `Upload all to ${deviceLabel(st, k)}`, icon: <Cpu size={13} />, disabled: !!st.devices[k]?.transfer,
        onSelect: () => void uploadProject(mfp.id, "all", [k]),
      })),
    ]);
  };

  const uploadTo = connected ? uploadTargets(mfp).map((k) => deviceLabel(useApp.getState(), k)).join(", ") : "";

  return (
    <div data-autoreload-ignore style={{ display: "flex", alignItems: "center", gap: 4, padding: "0 6px", flexShrink: 0, alignSelf: "center" }}>
      <span
        role="button" tabIndex={0}
        title={`${target[1]} · open Devices`}
        onClick={() => useApp.getState().openSidebarTab("devices")}
        style={{ display: "inline-flex", alignItems: "center", gap: 4, fontSize: 11, color: p.dimText, cursor: "pointer", maxWidth: 140, overflow: "hidden", whiteSpace: "nowrap", textOverflow: "ellipsis" }}
      >
        <Cpu size={12} />{target[0]}
      </span>
      <span style={{ display: "inline-flex" }}>
        <button type="button" style={{ ...btn(green), borderRadius: "4px 0 0 4px", opacity: runDisabled ? 0.45 : 1, cursor: runDisabled ? "default" : "pointer" }} disabled={runDisabled}
          title={runDisabled && targetRunning ? "Already running · Stop or Reload it"
            : targetRunning ? "Already running here · run it on another hub"
            : mfp.targets.length ? "Upload changed files and run every role on its hub" : "Upload changed files and run main.py on the active hub"}
          onClick={(e) => (targetRunning ? runMenu(e.currentTarget) : void runProject())}
          onContextMenu={(e) => { e.preventDefault(); runMenu(e.currentTarget); }}
        >
          <Play size={12} /> Run
        </button>
        <button type="button" style={{ ...btn(green), borderLeft: "none", borderRadius: "0 4px 4px 0", padding: "0 3px" }} title="More run targets"
          onClick={(e) => runMenu(e.currentTarget)}>
          <ChevronDown size={12} />
        </button>
      </span>
      {running && (
        <button type="button" style={btn(p.text)} disabled={busy} title="Reload: stop, upload changed files and run again on every hub running this project"
          onClick={() => void reloadProject()}>
          <RotateCw size={12} />
        </button>
      )}
      <button type="button" style={{ ...btn(red), opacity: running ? 1 : 0.45, cursor: running ? "pointer" : "default" }} disabled={!running}
        title={running ? "Stop the program on every hub running this project" : "No program running"}
        onClick={() => void stopProject()}>
        <Square size={12} />
      </button>
      <button type="button" style={{ ...btn(indigo), opacity: busy ? 0.5 : 1 }} disabled={busy}
        title={`Upload changed files${uploadTo ? ` to ${uploadTo}` : ""} · right-click for more`}
        onClick={() => void uploadProject(mfp.id, "changed")}
        onContextMenu={(e) => { e.preventDefault(); uploadMenu(e.currentTarget); }}
      >
        <Upload size={12} />
      </button>
    </div>
  );
}
