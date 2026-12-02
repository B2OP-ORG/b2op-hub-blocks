import { useApp } from "../../state/store";
import { GroupTitle, Note, Row, Toggle } from "./settingsFields";

export function DeviceSection() {
  const settings = useApp((s) => s.editorSettings);
  const update = useApp((s) => s.updateEditorSettings);
  return (
    <>
      <GroupTitle>Uploads</GroupTitle>
      <Note>
        Projects upload to <code>/sd/&lt;project-name&gt;/</code> on the hub. Boards without an SD card hold one project, directly
        in <code>/</code>; uploading a different project there asks before deleting what's on it. Upload and Run only send files that changed since the last upload
        (right-click Upload for "Upload all"). Run starts the project's <code>main.py</code> on the active hub, or every role of a
        multi-hub project on its own hub (Run ▾ → Roles & board).
      </Note>
      <GroupTitle>File system access</GroupTitle>
      <Row label="Allow access outside /sd/" help={<>Lets the Inspector's Files section browse and upload to <code>/</code>. Always on for boards without an SD card.</>}>
        <Toggle label="Allow root filesystem access" checked={settings.allowRoot} onChange={(v) => update({ allowRoot: v })} />
      </Row>
      <GroupTitle>Debugging</GroupTitle>
      <Row label="Echo BLE traffic over USB" help={<>When connected over USB, the hub copies every frame on its Bluetooth link to USB, and the console shows them as <code>[BLE …]</code> lines.</>}>
        <Toggle
          label="Echo BLE traffic over USB"
          checked={settings.bleEchoOverUsb}
          onChange={(v) => {
            update({ bleEchoOverUsb: v });
            // Every USB-connected hub that supports it.
            const st = useApp.getState();
            for (const k of st.deviceOrder) {
              st.devices[k]?.handle.echo?.set(v).catch(() => { /* old firmware / link gone */ });
            }
          }}
        />
      </Row>
    </>
  );
}
