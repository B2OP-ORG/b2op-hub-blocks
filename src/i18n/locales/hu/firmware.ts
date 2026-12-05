import type { Section } from "../../types";

export const firmware = {
  title: "Firmware-frissítés",
  unknownBoard: "Ehhez nincs firmware: {{board}}. Válaszd ki a lapodat lent.",
  revision: "Változat",
  installs: "Telepített firmware: <code>{{version}}</code>.",
  step1: "Csatlakoztasd a lapot USB-n a számítógéphez.",
  step2: "Kattints a <strong>Connect</strong> gombra, és válaszd ki a soros portot a böngésző ablakában.",
  portLinux: "<strong>Linux:</strong> <code>ttyACM0</code> (vagy <code>ttyACM1</code>…)",
  portWindows: "<strong>Windows:</strong> <code>COM3</code> (vagy amelyik megjelenik)",
  none: "Nincs elérhető firmware.",
  available: "Firmware-frissítés érhető el",
  current: "Jelenlegi",
  latest: "Legújabb",
  unknown: "ismeretlen",
  dontShow: "Ne jelenjenek meg értesítések firmware-frissítésről",
  skip: "Kihagyás",
  update: "Frissítés",
  search: "Lapok keresése",
  searchPlaceholder: "Lapok, modulok, fejlesztőlapok keresése…",
  noMatch: "Egy lap sem felel meg ennek: „{{query}}”.",
  more: "+{{count}} további",
} satisfies Section<"firmware">;
