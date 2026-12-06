import type { Section } from "../../types";

export const hubsDialog = {
  title: "Hubok és eszköz",
  heading: "„{{project}}” hubjai és eszköze",
  board: "Eszköz",
  projectBoard: "A projekt eszköze",
  boardAuto: "Automatikus (a csatlakoztatott eszköz típusa, egyébként B2OP Hub)",
  unknownBoard: "{{board}} (itt ismeretlen)",
  boardNote: "A blokk-eszköztár csak azokat a blokkokat mutatja, amelyeket ez az eszköz futtatni tud.",
  colHub: "Hub",
  colRuns: "Futtatja",
  colStatus: "Állapot",
  hubsNote: "Minden hub a projekt egy fájlját futtatja. A Futtatás egyszerre indítja őket; egy hub magától is futtatja a fájlját indításkor (képernyő nélkül) vagy a menüjéből. Minden projektfájl feltöltődik minden hubra.",
  hubsNoteEmpty: "Még egyetlen hub sincs hozzárendelve: a Futtatás az aktív hubon indítja a main.py-t. A csatlakoztatott hubokat itt vagy az Eszközök fülön rendelheted hozzá.",
  connected: "csatlakoztatva",
  notConnected: "nincs csatlakoztatva",
  notInProject: "(nincs ebben a projektben)",
  removeHub: "{{hub}} eltávolítása a projektből",
  fileBoards: "Eszköz fájlonként",
  fileBoardsNote: "Egy másfajta hub által futtatott fájl annak az eszköznek a blokkjait kínálhatja.",
  fileBoardAria: "{{file}} eszköze",
} satisfies Section<"hubsDialog">;
