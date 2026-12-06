import type { Section } from "../../types";

// Élő mód: a program a böngészőben fut (Pyodide), és onnan vezérli a hubot.
export const live = {
  noJspiTitle: "Ez a böngésző nem támogatja az élő módot",
  noJspiBody: "Az élő módhoz WebAssembly JSPI kell (Chrome vagy Edge 137 vagy újabb). Kapcsold ki az élő módot, és a program a hubon fut.",
  noFirmwareTitle: "A hub nem tud élő programot futtatni",
  noFirmwareBody: "{{device}} hubnak újabb firmware kell az élő módhoz (hubprotokoll 1.7). Frissítsd a firmware-t, vagy kapcsold ki az élő módot, és a program a hubon fut.",
  failed: "élő mód: {{error}}",
} satisfies Section<"live">;
