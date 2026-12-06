// Scene and remote editors.
export const editors = {
  panelTools: {
    outline: "Outline",
    properties: "Properties",
    palette: "Palette",
  },
  /** {{tools}}: the panels on that side, e.g. "Outline, Properties". */
  showHidePanels: "Show / hide {{tools}}",
  lspFailed: "LSP transport failed: {{error}}",
} as const;
