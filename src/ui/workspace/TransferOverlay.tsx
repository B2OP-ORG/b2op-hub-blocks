import { useEffect, useState } from "react";
import { createPortal } from "react-dom";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, useApp } from "../../state/store";
import { usePalette } from "../theme";
import { Button } from "../components/Button";
import { fmtBytes, fmtEta, fmtSpeed } from "../../utils/format";
import { t as tr } from "../../i18n";

/** Modal progress for device transfers: one row per device that is transferring. */
export function TransferOverlay() {
  const keys = useApp(useShallow((s) => s.deviceOrder.filter((k) => !!s.devices[k]?.transfer)));
  const labels = useApp(useShallow((s) => keys.map((k) => deviceLabel(s, k))));
  const p = usePalette();
  // Re-render periodically so speed/ETA stay fresh between progress events.
  const [, tick] = useState(0);
  const active = keys.length > 0;
  useEffect(() => {
    if (!active) return;
    const id = setInterval(() => tick((n) => n + 1), 500);
    return () => clearInterval(id);
  }, [active]);

  if (!active) return null;
  return createPortal(
    <div style={{ position: "fixed", inset: 0, zIndex: 40000, background: "rgba(0,0,0,0.5)", display: "flex", alignItems: "center", justifyContent: "center" }}>
      <div style={{
        background: p.surface, border: `1px solid ${p.border}`, borderRadius: 10, padding: "20px 28px",
        minWidth: 320, maxWidth: "90vw", boxShadow: "0 10px 30px rgba(0,0,0,0.4)", color: p.text,
        display: "flex", flexDirection: "column", gap: 18,
      }}>
        {keys.map((k, i) => <TransferRow key={k} deviceKey={k} device={labels[i] ?? ""} />)}
      </div>
    </div>,
    document.body,
  );
}

function TransferRow({ deviceKey, device }: { deviceKey: string; device: string }) {
  const t = useApp((s) => s.devices[deviceKey]?.transfer);
  const cancelled = useApp((s) => !!s.devices[deviceKey]?.transferCancel);
  const cancel = useApp((s) => s.cancelTransfer);
  const p = usePalette();
  if (!t) return null;
  const pct = t.total > 0 ? Math.min(100, Math.round((t.sent / t.total) * 100)) : 0;
  const elapsed = (Date.now() - t.startedAt) / 1000;
  const speed = elapsed > 0.5 && t.sent > 0 ? t.sent / elapsed : 0;
  const eta = speed > 0 && t.total > t.sent ? (t.total - t.sent) / speed : 0;
  return (
    <div>
      {device && <div style={{ fontSize: 11, fontWeight: 700, color: p.dimText, textTransform: "uppercase", letterSpacing: 0.4 }}>{device}</div>}
      <div style={{ fontWeight: 700, fontSize: 15, marginBottom: 4, overflowWrap: "anywhere" }}>{t.label}</div>
      {t.fileCount !== undefined && t.fileCount > 1 && (
        <div style={{ fontSize: 12, color: p.dimText, marginBottom: 10 }}>{tr("workspace.fileOf", { index: t.fileIndex ?? 1, count: t.fileCount })}</div>
      )}
      <div style={{ height: 8, borderRadius: 4, background: p.dark ? "#1a2a35" : "#e0f0f5", overflow: "hidden", margin: "10px 0 8px" }}>
        <div style={{ height: "100%", width: `${pct}%`, background: p.accent, borderRadius: 4, transition: "width 0.1s linear" }} />
      </div>
      <div style={{ fontSize: 12, color: p.dimText, marginBottom: 12, minHeight: 16 }}>
        {t.total > 0 && (
          <>
            {fmtBytes(t.sent)} / {fmtBytes(t.total)} ({pct}%)
            {speed > 0 && <> · {fmtSpeed(speed)}</>}
            {eta > 0 && <> · {fmtEta(eta)}</>}
          </>
        )}
      </div>
      <Button variant="dangerSoft" disabled={cancelled} onClick={() => cancel(deviceKey)} style={{ padding: "6px 18px" }}>
        {cancelled ? tr("workspace.cancelling") : tr("common.cancel")}
      </Button>
    </div>
  );
}
