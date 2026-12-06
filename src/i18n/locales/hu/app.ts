import type { Section } from "../../types";

export const app = {
  saveFailedTitle: "Nem sikerült menteni: „{{title}}”",
  saveFailedBody: "{{error}} A módosításaid még megvannak a szerkesztőben; csatlakoztasd újra a mappát a Projektek fülön, vagy töltsd le a projektet .zip-ként.",
  diskChangedTitle: "A fájlok megváltoztak a lemezen",
  diskChangedBody: "A megnyitott projekt mappáját a szerkesztőn kívül módosították, a szerkesztőben pedig még nem mentett változások vannak.",
  keepEditor: "A szerkesztő változatának megtartása",
  reloadFromDisk: "Újratöltés a lemezről",
  log: {
    saveFailed: "sikertelen mentés: {{title}}: {{error}}",
    reloadedFromDisk: "projekt újratöltve: a fájljai megváltoztak a lemezen",
  },
} satisfies Section<"app">;
