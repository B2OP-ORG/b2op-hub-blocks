import type { Section } from "../../types";

export const consoleMessages = {
  filterTitle: "Csak egy hub kimenetének megjelenítése (ekkor a REPL vele beszél)",
  allHubs: "Minden hub",
  clearTitle: "Konzol törlése (Ctrl+L)",
  clear: "Törlés",
  noRepl: "Ennek az eszköznek nincs REPL-je",
  connectHub: "Csatlakoztass egy hubot a REPL használatához",
  programRunning: "Program fut…",
  input: "Python kifejezés vagy utasítás · Enter: küldés",
  inputOnDevice: "{{device}}: Python kifejezés vagy utasítás · Enter: küldés",
  send: "Küldés",
} satisfies Section<"console">;
