import type { Section } from "../../types";

export const explorer = {
  renameFailed: "Nem lehet átnevezni",
  newPython: "Új Python-fájl…",
  newBlocks: "Új blokkfájl…",
  newFolder: "Új mappa…",
  newScene: "Új jelenet (képernyőelrendezés)…",
  openRemote: "Távirányító megnyitása",
  newRemote: "Új távirányító",
  importFiles: "Fájlok importálása a számítógépről…",
  uploadChanged: "Módosított fájlok feltöltése",
  uploadAll: "Minden fájl feltöltése",
  hubsBoard: "Hubok és eszköz…",
  runFile: "Fájl futtatása",
  runOnHub: "A fájlt futtató hub…",
  uploadFile: "Fájl feltöltése",
  empty: "Ez a projekt üres. Jobb kattintással hozhatsz létre fájlt. A futtatáshoz egy <code>main.py</code> kell a legfelső szinten.",
  changedSinceUpload: "Az utolsó feltöltés óta módosult",
} satisfies Section<"explorer">;
