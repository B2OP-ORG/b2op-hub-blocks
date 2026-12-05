// App-wide messages (saving, files changed on disk).
export const app = {
  saveFailedTitle: "Couldn't save \"{{title}}\"",
  saveFailedBody: "{{error}} Your changes are still in the editor; reconnect the folder in the Projects tab, or download the project as .zip.",
  diskChangedTitle: "Files changed on disk",
  diskChangedBody: "The open project's folder was changed outside the editor, and the editor has changes that aren't saved yet.",
  keepEditor: "Keep the editor's version",
  reloadFromDisk: "Reload from disk",
  log: {
    saveFailed: "save failed: {{title}}: {{error}}",
    reloadedFromDisk: "project reloaded: its files changed on disk",
  },
} as const;
