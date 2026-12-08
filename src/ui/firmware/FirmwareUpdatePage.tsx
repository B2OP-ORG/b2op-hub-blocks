import "esp-web-tools/dist/web/install-button.js";
import { useState } from "react";
import { useApp } from "../../state/store";
import { FW_CATALOG_URL, type FirmwareEntry, firmwareCatalog, firmwareFor, firmwareRevisions, loadFirmwareCatalog, useFirmwareCatalog } from "../../device/firmwareCatalog";
import { Select } from "../components/Select";
import { Button } from "../components/Button";
import { showConfirm } from "../dialog/api";
import { BoardPicker } from "./BoardPicker";
import { Trans } from "react-i18next";
import { t } from "../../i18n";

declare module "react" {
  namespace JSX {
    interface IntrinsicElements {
      "esp-web-install-button": React.DetailedHTMLProps<React.HTMLAttributes<HTMLElement>, HTMLElement> & {
        manifest: string;
      };
    }
  }
}

interface Props {
  /** Board model / revision to preselect (the device it was opened for; "" when none). */
  boardName: string;
  boardVersion: string;
  /**
   * Opened from a device's update prompt: show only that board, with a
   * "Change board" button that warns before revealing the picker.
   */
  lockBoard?: boolean;
  onBack: () => void;
}

/** Firmware to preselect: the given board revision, else that board's first revision, else the first hosted one. */
function initialEntry(boardName: string, boardVersion: string) {
  return firmwareFor(boardName, boardVersion) ?? firmwareRevisions(boardName)[0] ?? firmwareCatalog()[0];
}

export function FirmwareUpdatePage({ boardName, boardVersion, lockBoard = false, onBack }: Props) {
  const dark = useApp((s) => s.editorSettings.darkMode);
  const catalog = useFirmwareCatalog();
  /** Picked by the user; until then (and while the catalog loads) the initial entry. */
  const [selected, setSelected] = useState<FirmwareEntry | undefined>();
  const [unlocked, setUnlocked] = useState(false);
  const entry = (selected && firmwareFor(selected.board, selected.revision)) ?? initialEntry(boardName, boardVersion);
  /** Board picker hidden: only the device's own board (when it has hosted firmware). */
  const locked = lockBoard && !unlocked && !!firmwareFor(boardName, boardVersion);
  const manifestUrl = entry ? new URL(entry.manifestFile, FW_CATALOG_URL).href : null;
  const revisions = entry ? firmwareRevisions(entry.board) : [];
  /** Opened for a device whose exact board revision has no hosted firmware. */
  const unknownDevice = catalog === "ready" && !!boardName && !firmwareFor(boardName, boardVersion);

  const page: React.CSSProperties = {
    position: "fixed",
    inset: 0,
    background: dark ? "#06090b" : "#eaf4f7",
    color: dark ? "#dff5fb" : "#0b3b48",
    display: "flex",
    flexDirection: "column",
    alignItems: "center",
    justifyContent: "safe center",
    overflowY: "auto",
    zIndex: 900,
    padding: 24,
  };

  const backBtn: React.CSSProperties = {
    position: "absolute",
    top: 16,
    left: 16,
    padding: "6px 14px",
    background: "transparent",
    border: dark ? "1px solid #164e63" : "1px solid #b6dbe4",
    color: dark ? "#dff5fb" : "#0b3b48",
    borderRadius: 6,
    cursor: "pointer",
    fontWeight: 600,
    fontSize: 14,
  };

  const card: React.CSSProperties = {
    background: dark ? "#0b1216" : "#ffffff",
    border: dark ? "1px solid #164e63" : "1px solid #b6dbe4",
    borderRadius: 12,
    padding: "28px 32px",
    maxWidth: 520,
    width: "100%",
    boxShadow: dark ? "0 10px 30px rgba(0,0,0,0.5)" : "0 10px 30px rgba(0,111,143,0.15)",
  };

  const stepStyle: React.CSSProperties = {
    fontSize: 14,
    margin: "8px 0",
    lineHeight: 1.6,
  };

  const hintStyle: React.CSSProperties = {
    fontSize: 12,
    opacity: 0.55,
    marginTop: 6,
    marginBottom: 16,
    lineHeight: 1.5,
  };

  async function changeBoard(): Promise<void> {
    const ok = await showConfirm(t("firmware.changeBoardTitle"), t("firmware.changeBoardWarning", { board: `${boardName} ${boardVersion}` }), {
      confirmLabel: t("firmware.changeBoardConfirm"),
      danger: true,
    });
    if (ok) setUnlocked(true);
  }

  const labelStyle: React.CSSProperties = { fontSize: 12, fontWeight: 600, opacity: 0.7, marginBottom: 4 };

  return (
    <div style={page}>
      <button type="button" style={backBtn} onClick={onBack}>← {t("docs.back")}</button>
      <div style={card}>
        <h3 style={{ marginTop: 0, marginBottom: 16 }}>{t("firmware.title")}</h3>
        {unknownDevice && (
          <p style={{ ...hintStyle, opacity: 0.8, marginTop: 0 }}>
            {t("firmware.unknownBoard", { board: `${boardName} ${boardVersion}`.trim() })}
          </p>
        )}
        {entry && locked && (
          <div style={{ marginBottom: 10 }}>
            <div style={labelStyle}>{t("hubsDialog.board")}</div>
            <div style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 10 }}>
              <strong style={{ fontSize: 14 }}>{entry.board} {entry.revision}</strong>
              <Button size="sm" onClick={() => void changeBoard()}>{t("firmware.changeBoard")}</Button>
            </div>
          </div>
        )}
        {entry && !locked && (
          <div style={{ marginBottom: 10 }}>
            <div style={labelStyle}>{t("hubsDialog.board")}</div>
            <BoardPicker value={entry.board} onChange={(b) => b !== entry.board && setSelected(firmwareRevisions(b)[0])} />
            {revisions.length > 1 && (
              <label style={{ display: "flex", alignItems: "center", gap: 10, marginTop: 8 }}>
                <div style={{ ...labelStyle, marginBottom: 0 }}>{t("firmware.revision")}</div>
                <Select value={entry.revision} aria-label={t("firmware.revision")} onChange={(r) => setSelected(firmwareFor(entry.board, r))}>
                  {revisions.map((e) => <option key={e.revision} value={e.revision}>{e.revision}</option>)}
                </Select>
              </label>
            )}
          </div>
        )}
        {entry && (
          <p style={{ ...hintStyle, marginTop: 0 }}>
            {entry.description ? <>{entry.description} </> : null}<Trans i18nKey="firmware.installs" values={{ version: entry.latestFwVersion }} />
          </p>
        )}
        {entry && manifestUrl ? (
          <>
            <ol style={{ paddingLeft: 20, margin: "0 0 4px 0" }}>
              {entry.prepare && <li style={stepStyle}>{entry.prepare}</li>}
              <li style={stepStyle}>{t("firmware.step1")}</li>
              <li style={stepStyle}>
                <Trans i18nKey="firmware.step2" />
                <br />
                <span style={{ fontSize: 13, opacity: 0.75 }}>
                  <Trans i18nKey="firmware.portLinux" /> &nbsp;·&nbsp; <Trans i18nKey="firmware.portWindows" />
                </span>
              </li>
            </ol>
            {entry.bootHint && <p style={hintStyle}>{entry.bootHint}</p>}
            <esp-web-install-button key={manifestUrl} manifest={manifestUrl} />
          </>
        ) : catalog === "error" ? (
          <div style={{ display: "flex", alignItems: "center", justifyContent: "space-between", gap: 10 }}>
            <p style={{ opacity: 0.8, margin: 0 }}>{t("firmware.loadFailed")}</p>
            <Button size="sm" onClick={() => void loadFirmwareCatalog().catch(() => {})}>{t("firmware.retry")}</Button>
          </div>
        ) : (
          <p style={{ opacity: 0.5 }}>{catalog === "ready" ? t("firmware.none") : t("firmware.loading")}</p>
        )}
      </div>
    </div>
  );
}
