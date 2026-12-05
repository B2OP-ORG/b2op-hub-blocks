import type { Section } from "../../types";

export const editors = {
  panelTools: {
    outline: "Szerkezet",
    properties: "Tulajdonságok",
    palette: "Paletta",
  },
  showHidePanels: "Megjelenítés / elrejtés: {{tools}}",
  lspFailed: "Az LSP-kapcsolat hibája: {{error}}",
} satisfies Section<"editors">;
