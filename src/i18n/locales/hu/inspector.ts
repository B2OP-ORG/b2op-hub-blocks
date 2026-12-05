import type { Section } from "../../types";

export const inspector = {
  connectHub: "Csatlakoztass egy hubot az Eszközök fülön, hogy lásd az élő adatait és az SD-kártyáját.",
  deviceToInspect: "Vizsgált eszköz",
  activeSuffix: " (aktív)",
  unpin: "Rögzítés feloldása: az aktív eszköz követése",
  pin: "Rögzítés: ez az eszköz látszik akkor is, ha egy másik lesz aktív",
  live: "Élő",
  liveModeTitle: "A Pyodide élő mód be- és kikapcsolása ennél a projektnél",
  liveMode: "Élő mód",
  files: "Fájlok",
} satisfies Section<"inspector">;
