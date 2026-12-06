import type { Section } from "../../types";

export const sidebar = {
  tabs: {
    explorer: "Intéző",
    projects: "Projektek",
    devices: "Eszközök",
    inspector: "Eszköz részletei",
    docs: "Súgó",
    examples: "Példák",
  },
  hideTab: "„{{tab}}” elrejtése",
  showTab: "„{{tab}}” megjelenítése",
  moveUp: "Mozgatás fel",
  moveDown: "Mozgatás le",
  moveLeft: "Oldalsáv balra",
  moveRight: "Oldalsáv jobbra",
  expand: "Oldalsáv kinyitása",
  collapse: "Oldalsáv becsukása",
} satisfies Section<"sidebar">;
