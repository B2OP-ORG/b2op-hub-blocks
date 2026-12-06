// Shared UI building blocks (src/ui/components).
export const components = {
  color: {
    useDefaultTitle: "Use the theme default",
    default: "default",
    setColor: "theme default · set",
  },
  error: {
    title: "Something went wrong",
    retry: "Try again",
  },
  modeToggle: {
    switchTo: "Click to switch to {{mode}}",
  },
  inPython: "In Python",
  rotateTitle: "Rotate (close to the widget: big steps, further away: small steps)",
  resizeTitle: "Drag to resize · double-click to reset",
  openPanelTitle: "Drag or click to open",
  working: "Working…",
  trash: {
    title: "Drag a widget here to delete it",
    releasePutBack: "Release to put it back",
    dropPutBack: "Drop here to put it back",
    releaseDelete: "Release to delete",
    dropDelete: "Drop here to delete",
  },
  undo: "Undo (Ctrl Z)",
  redo: "Redo (Ctrl Shift Z)",
  zoom: {
    reset: "Reset zoom (Ctrl 0)",
    out: "Zoom out (Ctrl −)",
    in: "Zoom in (Ctrl +)",
  },
  cantOpen: "Can't open {{name}}",
} as const;
