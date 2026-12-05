// Roles of multi-hub projects.
export const roles = {
  /** Default name of a new role; stored in the project. */
  defaultName: "Robot {{n}}",
  newTitle: "New role",
  newBody: "A role is one hub of this project. It runs {{entry}}.",
  newBodyPick: "A role is one hub of this project. It runs a file you pick.",
  add: "Add",
  exists: "A role with this name exists.",
  whichRuns: "Which role runs {{entry}}?",
  runsAlready: "runs it already",
  nowRuns: "now runs {{entry}}",
  newRole: "New role…",
  newRoleDetail: "Add another hub to this project",
  explain: "Roles let one project run different files on several hubs at once.",
} as const;
