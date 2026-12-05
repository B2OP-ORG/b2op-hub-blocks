import type { Section } from "../../types";

export const examples = {
  none: "Nincsenek példák.",
  hint: "Kattints egy példára a kódja megtekintéséhez. Jobb kattintással megnyithatod új projektként, vagy hozzáadhatod a sajátodhoz.",
  preview: "Előnézet",
  openAsProject: "Megnyitás új projektként",
  openAsProjectMain: "Megnyitás új projektként (main.py-ként)",
  addFilesToCurrent: "Fájlok hozzáadása a jelenlegi projekthez",
  addToCurrent: "Hozzáadás a jelenlegi projekthez",
  addToOther: "Hozzáadás másik projekthez…",
  copyCode: "Kód másolása",
  multiFileTitle: "Többfájlos példa · jobb kattintás: lehetőségek",
  fileTitle: "{{id}} · jobb kattintás: lehetőségek",
  loadFailed: "Nem sikerült betölteni a példát",
  addTo: "„{{title}}” hozzáadása ehhez…",
  fetchFailed: "Nem sikerült betölteni a példát: {{path}} ({{status}})",
} satisfies Section<"examples">;
