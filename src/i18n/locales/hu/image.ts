import type { Section } from "../../types";

export const image = {
  cropFailed: "Nem lehet levágni",
  restoreFailed: "Nem lehet visszaállítani",
  fit: "Kép igazítása a nézethez",
  cropSize: "{{w}} × {{h}} / {{sw}} × {{sh}}",
  all: "Mind",
  allTitle: "A teljes eredeti kijelölése",
  apply: "Alkalmaz",
  applyTitle: "Levágás a téglalapra (az eredeti megmarad)",
  cancelTitle: "Kilépés a vágásból változtatás nélkül",
  crop: "Vágás",
  cropTitle: "A kép levágása (a teljes eredeti tárolva marad)",
  restore: "Eredeti visszaállítása",
  restoreTitle: "Vágás visszavonása: vissza a teljes eredetihez",
  downloadTitle: "Kép letöltése",
  originalMissing: "Az eredeti kép nincs tárolva ebben a böngészőben.",
  dataMissing: "A kép adatai nincsenek tárolva ebben a böngészőben.",
  noCanvas: "A canvas nem érhető el.",
  encodeFailed: "Nem sikerült a PNG kódolása.",
  missingBody: "A kép adatai nincsenek tárolva ebben a böngészőben (törölték, vagy a projekt egy másik böngészőből jött nélküle). Importáld újra a képet, vagy töltsd be a hubról.",
  readOnly: "csak olvasható",
} satisfies Section<"image">;
