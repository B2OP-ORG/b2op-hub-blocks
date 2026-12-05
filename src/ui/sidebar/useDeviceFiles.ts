import { useCallback, useEffect, useState } from "react";
import { useApp } from "../../state/store";
import type { DirEntry } from "../../device/protocol";
import { CancelledError } from "../../run/deviceSync";
import { showAlert } from "../dialog";
import { t } from "../../i18n";

/**
 * Browsing state of a hub's files (from /sd, or / on boards without an SD
 * card, which can always browse the whole file system): current folder, its entries (folders
 * first), loading / error / busy flags, and `op` to run a device operation with
 * a busy state, console log + error popup, then refresh.
 */
/** Device file operations; `deviceFiles.failed.<op>` titles the error. */
export type DeviceFileOp = "rename" | "copy" | "move" | "delete" | "download" | "upload" | "createFolder" | "loadFolder" | "loadFile";

export function useDeviceFiles(deviceKey: string | null, active: boolean) {
  const device = useApp((s) => (deviceKey ? s.devices[deviceKey]?.handle.files : undefined));
  const noSd = useApp((s) => {
    const profile = deviceKey ? s.devices[deviceKey]?.handle.profile : null;
    return !!profile && !profile.features.includes("sd");
  });
  const allowRoot = useApp((s) => s.editorSettings.allowRoot) || noSd;
  const home = noSd ? "/" : "/sd";
  const appendConsole = useApp((s) => s.appendConsole);

  const [cwd, setCwd] = useState(home);
  const [entries, setEntries] = useState<DirEntry[]>([]);
  const [loading, setLoading] = useState(false);
  const [error, setError] = useState<string | null>(null);
  const [busy, setBusy] = useState(false);

  const refresh = useCallback(async (path = cwd) => {
    if (!device) return;
    setLoading(true);
    setError(null);
    try {
      const result = await device.ls(path);
      result.sort((a, b) => (a.isDir !== b.isDir ? (a.isDir ? -1 : 1) : a.name.localeCompare(b.name, undefined, { numeric: true })));
      setEntries(result);
    } catch (e) {
      setError((e as Error).message);
      setEntries([]);
    } finally {
      setLoading(false);
    }
  }, [device, cwd]);

  // Load when the tab is shown, the path changes, or a hub connects.
  useEffect(() => {
    if (active && device) void refresh(cwd);
  }, [active, device, cwd]); // eslint-disable-line react-hooks/exhaustive-deps

  useEffect(() => {
    if (!allowRoot && !cwd.startsWith("/sd")) setCwd("/sd");
  }, [allowRoot, cwd]);

  // Another device: start at its SD card (or flash) root.
  useEffect(() => { setCwd(home); setEntries([]); }, [deviceKey, home]);

  /** Run a device operation with busy state + error popup, then refresh. */
  const op = async (label: DeviceFileOp, fn: () => Promise<void>, refreshAfter = true) => {
    setBusy(true);
    try {
      await fn();
      if (refreshAfter) await refresh();
    } catch (e) {
      if (e instanceof CancelledError || (e as Error).message === "Cancelled") {
        appendConsole("info", `[${t("deviceFiles.log.cancelled", { op: t(`deviceFiles.ops.${label}`) })}]\n`, deviceKey ?? undefined);
      } else {
        appendConsole("err", `[${t("deviceFiles.log.failed", { op: t(`deviceFiles.ops.${label}`), error: (e as Error).message })}]\n`, deviceKey ?? undefined);
        await showAlert(t(`deviceFiles.failed.${label}`), (e as Error).message);
      }
    } finally {
      setBusy(false);
    }
  };

  return { cwd, setCwd, entries, loading, error, busy, refresh, op, allowRoot, minRoot: allowRoot ? "/" : "/sd" };
}
