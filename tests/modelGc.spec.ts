import { describe, expect, it } from "vitest";
import type * as monaco from "monaco-editor";
import { useApp } from "../src/state/store";
import { newMultiFileProject } from "../src/project/format";
import { installModelGc } from "../src/ui/editor/modelGc";

/** Minimal Monaco namespace: models by URI, editors showing some of them. */
function fakeMonaco() {
  const models: { uri: { toString(): string }; disposed: boolean; dispose(): void }[] = [];
  const shown: unknown[] = [];
  const add = (uri: string) => {
    const model = { uri: { toString: () => uri }, disposed: false, dispose() { this.disposed = true; models.splice(models.indexOf(this), 1); } };
    models.push(model);
    return model;
  };
  const m = {
    editor: {
      getModels: () => [...models],
      getEditors: () => shown.map((model) => ({ getModel: () => model })),
    },
  } as unknown as typeof monaco;
  return { m, add, shown };
}

describe("Monaco model GC", () => {
  it("drops the old project's models at once when another project becomes active", () => {
    const { m, add, shown } = fakeMonaco();
    const a = newMultiFileProject("A");
    useApp.setState({ mfp: a, openFileIds: a.files.map((f) => f.id), activeFileId: a.files[0].id });
    installModelGc(m);
    const name = a.files[0].name; // main.py in both projects
    const hiddenTab = add(`file:///workspace/${name}`); // open tab of A, not shown
    const visible = add("file:///workspace/other.py");
    shown.push(visible);

    const b = newMultiFileProject("B");
    expect(b.files[0].name).toBe(name);
    useApp.setState({ mfp: b, openFileIds: b.files.map((f) => f.id), activeFileId: b.files[0].id });

    // B's main.py must not pick up A's main.py model (text + undo history).
    expect(hiddenTab.disposed).toBe(true);
    // Still shown by A's editor until React unmounts it (that disposes it).
    expect(visible.disposed).toBe(false);
  });
});

describe("editor reload when the active file is replaced", () => {
  it("bumps editorEpoch only when the active file is overwritten", () => {
    const p = newMultiFileProject("C");
    useApp.setState({ mfp: p, openFileIds: [p.files[0].id], activeFileId: p.files[0].id });
    const s = useApp.getState();
    const before = s.editorEpoch;
    s.addFilesToProject(p.id, [{ name: "other.py", content: "x = 1\n" }], true);
    expect(useApp.getState().editorEpoch).toBe(before); // new file: editor untouched
    useApp.getState().addFilesToProject(p.id, [{ name: p.files[0].name, content: "y = 2\n" }], true);
    const after = useApp.getState();
    expect(after.editorEpoch).toBe(before + 1);
    expect(after.mfp.files.find((f) => f.id === p.files[0].id)?.content).toBe("y = 2\n");
  });
});
