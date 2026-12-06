import type { Section } from "../../types";

export const workspace = {
  hidePython: "Python-előnézet elrejtése",
  showPython: "Python-előnézet megjelenítése",
  close: "Bezárás",
  closeOthers: "A többi bezárása",
  closeAll: "Összes bezárása",
  changedTitle: "{{name}} · az utolsó feltöltés óta módosult",
  changedClose: "Az utolsó feltöltés óta módosult · bezárás",
  exampleTabTitle: "Példa előnézete (csak olvasható): {{ref}}",
  docsTabTitle: "Súgó: {{title}}",
  examplePreview: "Példa · csak olvasható előnézet",
  addToMyProject: "Hozzáadás a projektemhez",
  noFile: "Nincs megnyitott fájl.",
  openFile: "{{name}} megnyitása",
  newFile: "Új fájl…",
  pythonResize: "Húzd az átméretezéshez · dupla kattintás: Python-kód elrejtése",
  pythonShow: "Húzd vagy kattints duplán a Python-kód megjelenítéséhez",
  drawerResize: "Húzd az átméretezéshez · dupla kattintás: be- és kicsukás",
  console: "Konzol",
  fileOf: "{{index}}. fájl / {{count}}",
  cancelling: "Megszakítás…",
} satisfies Section<"workspace">;
