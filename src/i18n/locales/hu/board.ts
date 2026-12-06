import type { Section } from "../../types";

export const board = {
  sourceRole: "A(z) „{{role}}” szerep eszköze, amely ezt a fájlt futtatja.",
  sourceProject: "A projekt eszköze.",
  sourceConnected: "Nincs kiválasztott eszköz: a csatlakoztatott eszköz típusát használja.",
  sourceDefault: "Nincs kiválasztott eszköz.",
  unseen: "Ez a böngésző még nem látta ezt az eszközt: minden blokk elérhető.",
  clickToChoose: "Kattints az eszköz kiválasztásához.",
  chipLabel: "Eszköz: {{board}}. Eszköz kiválasztása",
} satisfies Section<"board">;
