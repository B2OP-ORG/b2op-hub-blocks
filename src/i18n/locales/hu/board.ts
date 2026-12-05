import type { Section } from "../../types";

export const board = {
  sourceRole: "A(z) „{{role}}” szerep lapja, amely ezt a fájlt futtatja.",
  sourceProject: "A projekt lapja.",
  sourceConnected: "Nincs kiválasztott lap: a csatlakoztatott lap típusát használja.",
  sourceDefault: "Nincs kiválasztott lap.",
  unseen: "Ez a böngésző még nem látta ezt a lapot: minden blokk elérhető.",
  clickToChoose: "Kattints a lap kiválasztásához.",
  chipLabel: "Lap: {{board}}. Lap kiválasztása",
} satisfies Section<"board">;
