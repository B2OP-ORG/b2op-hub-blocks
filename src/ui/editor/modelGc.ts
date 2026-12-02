// Disposes Monaco text models nobody needs any more.
//
// @monaco-editor/react creates one model per `path` and keeps it when the
// editor switches to another path (it only disposes the model shown at
// unmount), so every file, example and project visited would stay in memory.
// Kept: models shown in an editor, and those of the active project's open
// tabs (their undo history survives tab switches).
//
// Model URIs come from file paths, so another project's file with the same
// path would pick up a kept model (its text and undo history): when the
// active project changes, every model not shown is dropped at once.

import type * as monaco from "monaco-editor";
import { useApp } from "../../state/store";
import { projectFileUri } from "../../lsp/projectFiles";

const WORKSPACE = "file:///workspace/";

function collect(m: typeof monaco, keepTabs = true): void {
  const s = useApp.getState();
  const keep = new Set<string>();
  if (keepTabs) {
    for (const id of s.openFileIds) {
      const f = s.mfp.files.find((x) => x.id === id);
      if (f) keep.add(projectFileUri(f.name));
    }
  }
  const shown = new Set(m.editor.getEditors().map((e) => e.getModel()));
  for (const model of m.editor.getModels()) {
    const uri = model.uri.toString();
    if (!uri.startsWith(WORKSPACE) || keep.has(uri) || shown.has(model)) continue;
    model.dispose();
  }
}

let installed = false;

/** Start collecting on tab / project / file changes. Idempotent. */
export function installModelGc(m: typeof monaco): void {
  if (installed) return;
  installed = true;
  let lastOpen: unknown = null;
  let lastFiles: unknown = null;
  let lastExtra: unknown = null;
  let lastProject = useApp.getState().mfp.id;
  let scheduled = false;
  useApp.subscribe((s) => {
    if (s.mfp.id !== lastProject) {
      lastProject = s.mfp.id;
      // Runs inside the switch, before React re-renders: the old project's
      // editors still show their models (disposed when they unmount).
      collect(m, false);
    }
    if (s.openFileIds === lastOpen && s.mfp.files === lastFiles && s.extraTabs === lastExtra) return;
    lastOpen = s.openFileIds;
    lastFiles = s.mfp.files;
    lastExtra = s.extraTabs;
    if (scheduled) return;
    scheduled = true;
    // After React has re-rendered, so editors already show their new model.
    setTimeout(() => {
      scheduled = false;
      collect(m);
    }, 1000);
  });
}
