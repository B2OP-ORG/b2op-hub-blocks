import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { act, cleanup, fireEvent, render, screen } from "@testing-library/react";
import { useApp } from "../src/state/store";
import { connect, disconnectAll } from "../src/run/connections";
import { newMultiFileProject } from "../src/project/format";
import { DevicesTab } from "../src/ui/sidebar/DevicesTab";
import { InspectorTab } from "../src/ui/sidebar/InspectorTab";
import { RunToolbar } from "../src/ui/workspace/RunToolbar";
import { TabBar } from "../src/ui/workspace/TabBar";
import { HubsDialog } from "../src/ui/run/HubsDialog";
import { TransferOverlay } from "../src/ui/workspace/TransferOverlay";
import { ConsoleHeaderActions, ReplPanel } from "../src/ui/console/ReplPanel";
import { ExplorerTab } from "../src/ui/sidebar/ExplorerTab";
import { ProjectsTab } from "../src/ui/sidebar/ProjectsTab";
import { ContextMenuHost } from "../src/ui/components/ContextMenu";
import type { MockTransport } from "../src/device/sim/mockHub";

// Rendering with two connected (simulated) hubs: catches selectors that return
// a fresh object per call (Zustand 5 then re-renders forever) and crashes.

async function hub(name: string, chipId: string): Promise<string> {
  let key: string | null = null;
  await act(async () => { key = await connect({ kind: "mock", mock: { name, chipId } }); });
  if (!key) throw new Error("connect failed");
  return key;
}

beforeEach(async () => {
  await disconnectAll();
  localStorage.clear();
  const p = newMultiFileProject("UI Test", "python");
  useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id, projects: [], uploads: {}, roleBindings: {}, console: [], knownDevices: [], consoleDevice: null, inspectorPin: null });
});

afterEach(async () => {
  cleanup();
  await act(async () => { await disconnectAll(); });
});

describe("device UI", () => {
  it("Devices tab lists connected hubs; clicking one makes it active", async () => {
    render(<DevicesTab />);
    expect(screen.getByText(/No hub connected/)).toBeTruthy();
    const a = await hub("Rex", "00000000000A");
    const b = await hub("Bolt", "00000000000B");
    expect(screen.getByText("Rex")).toBeTruthy();
    expect(screen.getByText("Bolt")).toBeTruthy();
    expect(useApp.getState().activeDeviceKey).toBe(a);
    fireEvent.click(screen.getByText("Bolt"));
    expect(useApp.getState().activeDeviceKey).toBe(b);
  });

  it("labels hubs with the same name by chip id", async () => {
    render(<DevicesTab />);
    await hub("Rex", "0000000044AA");
    await hub("Rex", "0000000055BB");
    expect(screen.getByText("Rex ·44AA")).toBeTruthy();
    expect(screen.getByText("Rex ·55BB")).toBeTruthy();
  });

  it("Inspector follows the active hub unless pinned", async () => {
    const a = await hub("Rex", "00000000000A");
    const b = await hub("Bolt", "00000000000B");
    render(<InspectorTab active />);
    const select = screen.getByTitle("Device to inspect") as HTMLSelectElement;
    expect(select.value).toBe(a);
    act(() => useApp.getState().setActiveDevice(b));
    expect(select.value).toBe(b);
    fireEvent.change(select, { target: { value: a } });
    expect(useApp.getState().inspectorPin).toBe(a);
    act(() => useApp.getState().setActiveDevice(b));
    expect(select.value).toBe(a);
  });

  it("Inspector streams the shown hub's state while open, and stops when closed / hidden", async () => {
    const a = await hub("Rex", "00000000000A");
    const t = useApp.getState().devices[a].handle.transport as MockTransport;
    t.liveSnapshot = { ...t.liveSnapshot, battery: { mv: 7400, pct: 42, state: 1 } };
    const view = render(<InspectorTab active />);
    await vi.waitFor(() => expect(useApp.getState().devices[a].live.batteryPct).toBe(42));
    expect(t.liveWatching).toBe(true);
    await act(async () => { t.emitLive({ portTypes: new Map([[0, 48]]), portValues: [{ port: 0, mode: 2, values: [90] }] }); });
    await vi.waitFor(() => expect(useApp.getState().devices[a].live.sensorValues.A).toEqual([90]));
    expect(screen.getByText("m2")).toBeTruthy();
    // Collapse the Live section: the panel unmounts, the hub stops streaming.
    fireEvent.click(screen.getByText("Live"));
    await vi.waitFor(() => expect(t.liveWatching).toBe(false));
    fireEvent.click(screen.getByText("Live"));
    await vi.waitFor(() => expect(t.liveWatching).toBe(true));
    // Both open: a resizable split between them; one closed: no split, remembered.
    expect(screen.getAllByRole("separator").length).toBe(1);
    fireEvent.click(screen.getByText("Files"));
    expect(screen.queryAllByRole("separator").length).toBe(0);
    expect(JSON.parse(localStorage.getItem("b2op.inspector.open")!)).toEqual({ live: true, files: false });
    // Tab hidden: stops too.
    view.rerender(<InspectorTab active={false} />);
    await vi.waitFor(() => expect(t.liveWatching).toBe(false));
  });

  it("tab bar, run toolbar, hubs dialog, devices tab, console and transfer overlay render with several hubs", async () => {
    const a = await hub("Rex", "00000000000A");
    await hub("Bolt", "00000000000B");
    const st = useApp.getState();
    st.bindHub("00000000000A", "main.py", "Rex");
    st.bindHub("0000000000FF", "main.py", "Away");
    st.setHubs(useApp.getState().mfp.hubs, [{ name: "Robot 2", entry: "b.py" }]);
    st.appendConsole("out", "hello from rex\n", a);
    render(<>
      <TabBar />
      <RunToolbar />
      <HubsDialog onClose={() => {}} />
      <DevicesTab />
      <ConsoleHeaderActions />
      <ReplPanel />
      <TransferOverlay />
      <ExplorerTab />
      <ProjectsTab />
    </>);
    expect(screen.getAllByText("1 hub").length).toBeGreaterThan(0);
    expect(screen.getAllByLabelText("File Rex runs").length).toBe(2); // Devices tab chip + dialog select
    expect(screen.getByText("main.py · not bound")).toBeTruthy(); // Bolt
    expect(screen.getByText("This project's other hubs")).toBeTruthy();
    expect(screen.getAllByText("Away").length).toBeGreaterThan(0);
    expect(screen.getByText("was role “Robot 2”")).toBeTruthy();
    expect(screen.getAllByText("[Rex]").length).toBeGreaterThan(0);
    expect(screen.getByText("hello from rex")).toBeTruthy();
    act(() => useApp.getState().setTransfer(a, { label: "Uploading main.py…", sent: 10, total: 100, startedAt: Date.now() }));
    expect(screen.getByText("Uploading main.py…")).toBeTruthy();
    act(() => useApp.getState().setTransfer(a, null));
    expect(screen.queryByText("Uploading main.py…")).toBeNull();
  });

  it("a hub that drops off disappears from the Devices tab", async () => {
    render(<DevicesTab />);
    const a = await hub("Rex", "00000000000A");
    await act(async () => { await useApp.getState().devices[a].handle.transport.disconnect(); });
    expect(screen.queryByText("Rex")).toBeNull();
  });
});

describe("Run button while running", () => {
  const runBtn = () => screen.getByText("Run").closest("button") as HTMLButtonElement;

  it("is disabled when the only hub already runs the program", async () => {
    const a = await hub("Rex", "00000000000A");
    render(<RunToolbar />);
    expect(runBtn().disabled).toBe(false);
    act(() => useApp.getState().setRunning(a, true));
    expect(runBtn().disabled).toBe(true);
  });

  it("offers the other hubs when the target runs and another hub is idle", async () => {
    const a = await hub("Rex", "00000000000A");
    await hub("Bolt", "00000000000B");
    render(<><RunToolbar /><ContextMenuHost /></>);
    act(() => useApp.getState().setRunning(a, true));
    expect(runBtn().disabled).toBe(false);
    fireEvent.click(runBtn());
    expect(screen.getByText("Run on Bolt")).toBeTruthy();
    expect((screen.getByText("Run on Rex").closest("button") as HTMLButtonElement).disabled).toBe(true);
    expect((screen.getByText("Run on Bolt").closest("button") as HTMLButtonElement).disabled).toBe(false);
  });
});
