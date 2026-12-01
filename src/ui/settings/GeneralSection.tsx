import { useState } from "react";
import { useApp } from "../../state/store";
import { FW_KEY } from "./constants";
import { GroupTitle, Note, Row, Toggle } from "./settingsFields";
import { Button } from "../components/Button";
import { clearDataFlow, endGuestFlow, startGuestFlow } from "../actions/storage";

export function GeneralSection() {
  const settings = useApp((s) => s.editorSettings);
  const update = useApp((s) => s.updateEditorSettings);
  const guest = useApp((s) => s.guest);
  const [fwNotifs, setFwNotifs] = useState(() => {
    try { return localStorage.getItem(FW_KEY) !== "true"; } catch { return true; }
  });
  return (
    <>
      <GroupTitle>Appearance</GroupTitle>
      <Row label="Dark mode" help="Applies to the whole app, including the code editor.">
        <Toggle label="Dark mode" checked={settings.darkMode} onChange={(v) => update({ darkMode: v })} />
      </Row>
      <GroupTitle>Notifications</GroupTitle>
      <Row label="Firmware update notifications" help="Prompt when the connected hub runs older firmware than the latest release.">
        <Toggle
          label="Firmware update notifications"
          checked={fwNotifs}
          onChange={(v) => {
            setFwNotifs(v);
            try { if (v) localStorage.removeItem(FW_KEY); else localStorage.setItem(FW_KEY, "true"); } catch { /* ignore */ }
          }}
        />
      </Row>
      <GroupTitle>Privacy</GroupTitle>
      <Note>
        Projects in the <i>This browser</i> list are visible to anyone using this browser. On a shared computer, keep projects in a
        folder of your own (Projects → Open workspace folder…, e.g. on a USB stick), or use a guest session.
      </Note>
      <Row label="Guest session" help={guest
        ? "On: projects are in memory only and gone when the tab closes. This browser's projects and folders are hidden meanwhile."
        : "Work without storing anything in this browser until the tab closes. The page reloads."}>
        {guest
          ? <Button onClick={() => void endGuestFlow()}>End guest session…</Button>
          : <Button onClick={() => void startGuestFlow()}>Start guest session…</Button>}
      </Row>
      <Row label="Clear my data" help="Delete every project, image, setting, remembered folder and hub stored in this browser. Folders on disk and hubs are not touched.">
        <Button variant="danger" onClick={() => void clearDataFlow()}>Clear my data…</Button>
      </Row>
    </>
  );
}
