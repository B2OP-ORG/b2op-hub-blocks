import type { Section } from "../../types";

export const components = {
  color: {
    useDefaultTitle: "A téma alapértékének használata",
    default: "alapértelmezett",
    setColor: "téma alapértéke · beállítás",
  },
  error: {
    title: "Valami hiba történt",
    retry: "Újrapróbálás",
  },
  modeToggle: {
    switchTo: "Kattints a váltáshoz: {{mode}}",
  },
  inPython: "Pythonban",
  rotateTitle: "Forgatás (az elemhez közel: nagy lépések, távolabb: kis lépések)",
  resizeTitle: "Húzd az átméretezéshez · dupla kattintás: alaphelyzet",
  openPanelTitle: "Húzd vagy kattints a megnyitáshoz",
  working: "Folyamatban…",
  trash: {
    title: "Húzz ide egy elemet a törléséhez",
    releasePutBack: "Engedd el a visszatevéshez",
    dropPutBack: "Ejtsd ide a visszatevéshez",
    releaseDelete: "Engedd el a törléshez",
    dropDelete: "Ejtsd ide a törléshez",
  },
  undo: "Visszavonás (Ctrl Z)",
  redo: "Mégis (Ctrl Shift Z)",
  zoom: {
    reset: "Nagyítás alaphelyzetbe (Ctrl 0)",
    out: "Kicsinyítés (Ctrl −)",
    in: "Nagyítás (Ctrl +)",
  },
  cantOpen: "Nem nyitható meg: {{name}}",
} satisfies Section<"components">;
