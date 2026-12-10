// Texts that only the desktop version (desktop/) shows; the web app does not use them.
// Run `npm run export-desktop` after a change here or in any other catalog.
export const desktop = {
  menu: {
    file: "File",
    view: "View",
    help: "Help",
    panels: "Panels",
  },

  commands: {
    newText: "New text file",
    closeEditor: "Close editor",
    nextEditor: "Next editor",
    previousEditor: "Previous editor",
    settings: "Settings…",
    quit: "Quit",
    palette: "Command palette…",
    darkMode: "Dark mode",
    zoomIn: "Zoom in",
    zoomOut: "Zoom out",
    zoomReset: "Reset zoom",
    resetLayout: "Reset layout",
    about: "About B2OP Hub Editor",
    togglePanel: "Panel: {{panel}}",
  },

  panels: {
    console: "Console",
    explorerEmpty: "No project is open.",
    devicesEmpty: "No hub is connected.",
    consoleEmpty: "Programs print their output here.",
    inspectorEmpty: "Nothing is selected.",
    editorsEmpty: "No file is open.",
  },

  palette: {
    placeholder: "Type a command",
    noMatch: "No matching command",
  },

  editor: {
    untitled: "Untitled {{number}}",
    closeTitle: "Close {{name}}?",
    closeBody: "Its changes are lost.",
    quitTitle: "Quit without saving?",
    quitBody_one: "{{count}} file has unsaved changes. They are lost.",
    quitBody_other: "{{count}} files have unsaved changes. They are lost.",
    discard: "Discard changes",
  },

  picker: {
    fileName: "File name",
    parentFolder: "Parent folder",
    home: "Home folder",
    emptyFolder: "This folder is empty.",
    cannotRead: "This folder cannot be read.",
    chooseFolder: "Choose this folder",
    replaceTitle: "Replace {{name}}?",
    replaceBody: "A file with this name already exists in this folder.",
    replace: "Replace",
    save: "Save",
  },

  settings: {
    search: "Search settings",
    noMatch: "No setting matches \"{{query}}\".",
    shortcuts: "Keyboard shortcuts",
    tools: "Tools",
    zoom: "Zoom",
    zoomHelp: "Enlarges the whole window, in addition to the scale of the display.",
    drawing: "Drawing",
    renderer: "Draw with",
    rendererHelp: "<b>Automatic</b> uses the graphics card when it works. Choose <b>processor</b> if the window flickers or stays empty. In use now: {{current}}.",
    rendererAuto: "Automatic",
    rendererGpu: "Graphics card",
    rendererSoftware: "Processor",
    autoReconnectHelp: "Hubs whose connection dropped and this project's hubs connect again on their own when they show up. A hub you disconnect stays disconnected until you connect it again.",
    saveFailed: "The settings could not be saved.",
    ignoredTitle: "The settings file cannot be read",
    ignoredBody: "The program starts with default settings. The old file was kept as {{file}}.",
  },

  shortcuts: {
    note: "Click a shortcut to change it, then press the new keys. Escape cancels, Delete removes the shortcut.",
    pressKeys: "Press keys…",
    none: "None",
    conflict: "Already used by \"{{command}}\"",
    needsModifier: "Letters and digits need Ctrl or Alt",
    reset: "Use the default",
  },

  tools: {
    note: "Programs that this app uses but does not contain. They are searched in the package, in <code>PATH</code> and in the usual folders.",
    pythonHelp: "Runs programs on this computer in live mode.",
    esptoolHelp: "Installs firmware over USB.",
    tyHelp: "Completion and error checking in the Python editor.",
    searching: "Searching…",
    found: "Version {{version}}, {{origin}}",
    originSettings: "chosen here",
    originBundled: "part of this package",
    originPath: "found in PATH",
    originWellKnown: "found in a usual folder",
    choose: "Choose…",
    automatic: "Search automatically",
    searchAgain: "Search again",
  },

  notices: {
    gpuFailed: "The graphics card stopped working. The window is now drawn by the processor.",
    dismiss: "Dismiss",
  },

  about: {
    version: "Version {{version}}",
    licence: "Free software under the GNU Affero General Public License, version 3 or later.",
    drawing: "Drawn by {{renderer}}",
  },

  errors: {
    fileRead: "{{file}} cannot be read.",
    fileWrite: "{{file}} cannot be written.",
    drawing: "The window cannot be drawn.",
    invalidJson: "The file is damaged.",
    directories: "The folders for settings and data cannot be found.",
    programNotFound: "{{program}} was not found.",
    programStart: "{{program}} cannot be started.",
    programTimeout: "{{program}} does not respond.",
    toolNotFound: "{{tool}} was not found.",
    toolBroken: "{{tool}} does not work.",
    toolTooOld: "{{tool}} {{version}} is too old. Needed: {{needed}}.",
    toolTooNew: "{{tool}} {{version}} is too new. Needed: {{needed}}.",
    toolStorePlaceholder: "{{tool}} is not installed. Windows only has a link to the Microsoft Store.",
  },
} as const;
