import { useState } from "react";
import { connectDevice, isB2opHandle, type DeviceHandle } from "../../device/drivers";
import { formatEchoFrame } from "../../device/protocol";
import { useApp } from "../../state/store";
import { saveLastDeviceName } from "../../settings/storage";
import { applyRemoteEvent } from "../../remote/session";

export type ConnectKind = "ble" | "serial" | "mock";

/** Connect / disconnect / stop the hub, wiring the device's events into the store. */
export function useDeviceConnection() {
  const handle = useApp((s) => s.deviceHandle);
  const setDevice = useApp((s) => s.setDevice);
  const setDeviceHandle = useApp((s) => s.setDeviceHandle);
  const setConnection = useApp((s) => s.setConnection);
  const setRunning = useApp((s) => s.setRunning);
  const setDeviceName = useApp((s) => s.setDeviceName);
  const appendConsole = useApp((s) => s.appendConsole);
  const [connBusy, setConnBusy] = useState(false);

  const connect = async (kind: ConnectKind) => {
    setConnBusy(true);
    setConnection("connecting");
    try {
      const h: DeviceHandle = await connectDevice({ kind }, {
        bleEchoOverUsb: () => useApp.getState().editorSettings.bleEchoOverUsb,
        listeners: {
          onDisconnect: () => {
            setConnection("disconnected");
            setDevice(null);
            setRunning(false);
            applyRemoteEvent({ op: "clear", ids: [] });
            appendConsole("info", "[device disconnected]\n");
          },
          onProgramEnd: (info) => {
            setRunning(false);
            appendConsole(info.ok ? "info" : "err", `[program ${info.ok ? "ended" : "error"}${info.message ? ": " + info.message : ""}]\n`);
          },
          onProgramStart: (info) => {
            setRunning(true);
            appendConsole("info", `[program running: ${info.path}]\n`);
          },
          onStdout: (t) => appendConsole("out", t),
          onStderr: (t) => appendConsole("err", t),
          onEcho: (f) => appendConsole("info", formatEchoFrame(f) + "\n"),
          onRemote: applyRemoteEvent,
        },
      });
      const { model } = h.identity;
      useApp.getState().setBoardInfo(model.name, model.version, model.fw);
      setDeviceHandle(h, isB2opHandle(h) ? h.client : null);
      setConnection("connected");
      setRunning(h.program?.isRunning() ?? false);
      // Friendly name from the device (B2OP 1.3+), else the transport's name.
      const name = h.identity.friendlyName || h.identity.transportName;
      saveLastDeviceName(name);
      setDeviceName(name);
      appendConsole("info", `[connected: ${name}]\n`);
    } catch (e) {
      setConnection("error", (e as Error).message);
      appendConsole("err", `[connect failed: ${(e as Error).message}]\n`);
    } finally {
      setConnBusy(false);
    }
  };

  const disconnect = async () => {
    if (!handle) return;
    setConnBusy(true);
    try {
      await handle.disconnect();
      applyRemoteEvent({ op: "clear", ids: [] });
      setDevice(null);
      setConnection("disconnected");
      setRunning(false);
    } finally {
      setConnBusy(false);
    }
  };

  const stop = async () => {
    if (!handle?.program) return;
    setConnBusy(true);
    try {
      await handle.program.stop();
      setRunning(false);
      appendConsole("info", "[stop]\n");
    } catch (e) {
      appendConsole("err", `[stop failed: ${(e as Error).message}]\n`);
    } finally {
      setConnBusy(false);
    }
  };

  return { connBusy, connect, disconnect, stop };
}
