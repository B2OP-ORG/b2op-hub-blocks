import { useEffect, useMemo, useRef, useState } from "react";
import { useShallow } from "zustand/react/shallow";
import { deviceLabel, useApp } from "../../state/store";
import { useDark } from "../theme";
import { parseAnsi } from "./ansi";
import { useInputHistory } from "./useInputHistory";
import { t } from "../../i18n";

const MONO = "ui-monospace, SFMono-Regular, Menlo, monospace";

/** Console drawer header: device filter (with several devices) and "Clear". */
export function ConsoleHeaderActions() {
  const clear = useApp((s) => s.clearConsole);
  const keys = useApp(useShallow((s) => s.deviceOrder));
  const labels = useApp(useShallow((s) => s.deviceOrder.map((k) => deviceLabel(s, k))));
  const filter = useApp((s) => (s.consoleDevice && s.devices[s.consoleDevice] ? s.consoleDevice : null));
  const setFilter = useApp((s) => s.setConsoleDevice);
  return (
    <span style={{ display: "inline-flex", alignItems: "center", gap: 6 }}>
    {keys.length > 1 && (
      <select
        value={filter ?? ""}
        onChange={(e) => setFilter(e.target.value || null)}
        onClick={(e) => e.stopPropagation()}
        title={t("console.filterTitle")}
        style={{ height: 16, fontSize: 10, background: "rgba(255,255,255,0.14)", color: "#fff", border: "1px solid rgba(255,255,255,0.35)", borderRadius: 3 }}
      >
        <option value="" style={{ color: "#000" }}>{t("console.allHubs")}</option>
        {keys.map((k, i) => <option key={k} value={k} style={{ color: "#000" }}>{labels[i]}</option>)}
      </select>
    )}
    <button
      type="button"
      onClick={clear}
      title={t("console.clearTitle")}
      style={{
        background: "rgba(255,255,255,0.14)",
        color: "#ffffff",
        border: "1px solid rgba(255,255,255,0.35)",
        padding: "0 8px",
        height: 16,
        lineHeight: "14px",
        cursor: "pointer",
        borderRadius: 3,
        fontWeight: 600,
        fontSize: 10,
        letterSpacing: 0.4,
        textTransform: "uppercase",
      }}
    >
      {t("console.clear")}
    </button>
    </span>
  );
}

export function ReplPanel() {
  const all = useApp((s) => s.console);
  const clear = useApp((s) => s.clearConsole);
  const appendConsole = useApp((s) => s.appendConsole);
  const filter = useApp((s) => (s.consoleDevice && s.devices[s.consoleDevice] ? s.consoleDevice : null));
  // REPL target: the filtered device, else the active one.
  const targetKey = useApp((s) => filter ?? s.activeDeviceKey);
  const program = useApp((s) => (targetKey ? s.devices[targetKey]?.handle.program : undefined));
  const running = useApp((s) => (targetKey ? !!s.devices[targetKey]?.running : false));
  const multi = useApp((s) => s.deviceOrder.length > 1);
  const names = useApp(useShallow((s) => {
    const out: Record<string, string> = {};
    for (const k of s.deviceOrder) out[k] = deviceLabel(s, k);
    for (const k of s.knownDevices) if (!out[k.key]) out[k.key] = deviceLabel(s, k.key);
    return out;
  }));
  const entries = useMemo(() => (filter ? all.filter((e) => !e.deviceKey || e.deviceKey === filter) : all), [all, filter]);
  const dark = useDark();

  const hist = useInputHistory();
  const { input } = hist;
  const [busy, setBusy] = useState(false);

  const outputRef = useRef<HTMLDivElement>(null);
  const inputRef = useRef<HTMLInputElement>(null);

  // Auto-scroll to bottom when entries change
  useEffect(() => {
    const el = outputRef.current;
    if (el) el.scrollTop = el.scrollHeight;
  }, [entries, busy]);

  const available = !!program && !running;
  const canExec = available && !busy;

  async function submit() {
    const code = input.trim();
    if (!code || !canExec) return;
    hist.commit(code);

    const key = targetKey ?? undefined;
    appendConsole("info", `>>> ${code}`, key);
    setBusy(true);
    try {
      const result = await program!.exec(code);
      if (result.error) {
        appendConsole("err", result.error, key);
      }
    } catch (e) {
      appendConsole("err", String(e), key);
    } finally {
      setBusy(false);
      // Keep typing without clicking back into the box.
      requestAnimationFrame(() => inputRef.current?.focus());
    }
  }

  function onKeyDown(e: React.KeyboardEvent<HTMLInputElement>) {
    if (e.key === "Enter") {
      e.preventDefault();
      void submit();
      return;
    }
    if (e.key === "Escape") {
      e.preventDefault();
      hist.clear();
      return;
    }
    if (e.key.toLowerCase() === "l" && (e.ctrlKey || e.metaKey)) {
      e.preventDefault();
      clear();
      return;
    }
    if (e.key === "ArrowUp") {
      e.preventDefault();
      hist.older();
      return;
    }
    if (e.key === "ArrowDown") {
      e.preventDefault();
      hist.newer();
    }
  }

  const bg = dark ? "#0b1216" : "#ffffff";
  const fg = dark ? "#e6f4fa" : "#0b3b48";
  const border = dark ? "#164e63" : "#b6dbe4";
  const infoColor = dark ? "#4cc3ff" : "#0e7490";
  const errColor = dark ? "#ff8a8a" : "#b91c1c";

  return (
    <div style={{ display: "flex", flexDirection: "column", height: "100%", background: bg, color: fg, fontFamily: MONO, fontSize: 12 }}>
      <div
        ref={outputRef}
        style={{ flex: 1, overflow: "auto", padding: "6px 10px", whiteSpace: "pre-wrap", overflowWrap: "anywhere" }}
        onMouseUp={() => {
          // Click (not a text selection) in the log focuses the prompt.
          if (!window.getSelection()?.toString()) inputRef.current?.focus();
        }}
      >
        {entries.map((e, i) => (
          <div key={i} style={{ color: e.kind === "err" ? errColor : e.kind === "info" ? infoColor : fg }}>
            {multi && !filter && e.deviceKey && <span style={{ color: infoColor, opacity: 0.75 }}>[{names[e.deviceKey] ?? e.deviceKey}] </span>}
            {parseAnsi(e.text)}
          </div>
        ))}
        {busy && <div style={{ color: "#a0a0a0" }}>…</div>}
      </div>
      <div style={{ display: "flex", borderTop: `1px solid ${border}`, padding: "3px 6px", gap: 4, background: dark ? "#071018" : "#f3f9fb", flexShrink: 0 }}>
        <span style={{ color: infoColor, alignSelf: "center", userSelect: "none", paddingRight: 4 }}>&gt;</span>
        <input
          ref={inputRef}
          style={{ flex: 1, background: "transparent", border: "none", outline: "none", color: fg, fontFamily: "inherit", fontSize: 12, opacity: available ? 1 : 0.4 }}
          value={input}
          disabled={!available}
          placeholder={!program ? (targetKey ? t("console.noRepl") : t("console.connectHub")) : running ? t("console.programRunning")
            : multi && targetKey ? t("console.inputOnDevice", { device: names[targetKey] ?? "" }) : t("console.input")}
          onChange={(e) => hist.setInput(e.target.value)}
          onKeyDown={onKeyDown}
        />
        <button
          type="button"
          style={{ background: "#0e7490", color: "#fff", border: "none", padding: "2px 10px", borderRadius: 4, cursor: canExec ? "pointer" : "default", fontWeight: 600, fontSize: 12, opacity: canExec ? 1 : 0.5 }}
          disabled={!canExec}
          // Keep focus in the input when clicking Send.
          onMouseDown={(e) => e.preventDefault()}
          onClick={() => void submit()}
        >
          {t("console.send")}
        </button>
      </div>
    </div>
  );
}
