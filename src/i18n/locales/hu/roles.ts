import type { Section } from "../../types";

export const roles = {
  defaultName: "Robot {{n}}",
  newTitle: "Új szerep",
  newBody: "Egy szerep a projekt egyik hubja. Ezt futtatja: {{entry}}.",
  newBodyPick: "Egy szerep a projekt egyik hubja. Egy általad választott fájlt futtat.",
  add: "Hozzáadás",
  exists: "Már van ilyen nevű szerep.",
  whichRuns: "Melyik szerep futtassa ezt: {{entry}}?",
  runsAlready: "már ezt futtatja",
  nowRuns: "mostantól ezt futtatja: {{entry}}",
  newRole: "Új szerep…",
  newRoleDetail: "Még egy hub hozzáadása a projekthez",
  explain: "A szerepekkel egy projekt egyszerre több hubon futtathat különböző fájlokat.",
} satisfies Section<"roles">;
