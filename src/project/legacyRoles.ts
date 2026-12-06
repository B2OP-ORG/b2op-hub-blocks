// Projects saved before hub bindings (editor < 2.12) had roles: "Robot 1 runs
// a.py", with the hub playing each role remembered per browser in
// localStorage (`b2op.roleBind.<projectId>`: roleId → device key). Converted
// on load to the project's own hub bindings:
//   - a role this browser bound to a hub (`chip:<id>` key) → HubBinding
//   - any other role → UnassignedEntry (the user picks a hub for it later)
//   - a role's board → settings.fileBoards[entry]
//   - a remote layout's `roles` → `files` (the entries of those roles)

import type { HubBinding, ProjectFile, UnassignedEntry } from "./format";

const LEGACY_BIND_KEY = (projectId: string) => `b2op.roleBind.${projectId}`;

interface LegacyRole { id: string; role: string; entry: string; board?: string }

function isRole(t: unknown): t is LegacyRole {
  const r = t as LegacyRole | null;
  return !!r && typeof r === "object" && typeof r.id === "string" && typeof r.role === "string" && typeof r.entry === "string";
}

/** This browser's old role → device key bindings of a project. */
function legacyBindings(projectId: string): Record<string, string> {
  try {
    const raw = localStorage.getItem(LEGACY_BIND_KEY(projectId));
    const v = raw ? JSON.parse(raw) as unknown : null;
    return v && typeof v === "object" ? v as Record<string, string> : {};
  } catch {
    return {};
  }
}

/** Forget a project's old role bindings (they live in the project now). */
export function dropLegacyBindings(projectId: string): void {
  try { localStorage.removeItem(LEGACY_BIND_KEY(projectId)); } catch { /* storage unavailable */ }
}

const REMOTE_EXT = ".remote";

/** Rewrite a layout's role ids to the entries of those roles. Unchanged when it has none / isn't JSON. */
function migrateLayout(content: string, entryOf: Map<string, string>): string {
  let raw: unknown;
  try { raw = JSON.parse(content); } catch { return content; }
  const l = raw as { roles?: unknown; files?: unknown } | null;
  if (!l || typeof l !== "object" || !Array.isArray(l.roles)) return content;
  const files = [...new Set(l.roles.map((r) => (typeof r === "string" ? entryOf.get(r) : undefined)).filter((x): x is string => !!x))];
  const { roles: _roles, ...rest } = l;
  return JSON.stringify(files.length ? { ...rest, files } : rest, null, 2) + "\n";
}

export interface RolesMigration {
  hubs: HubBinding[];
  unassigned: UnassignedEntry[];
  fileBoards: Record<string, string>;
  files: ProjectFile[];
}

export function migrateRoles(projectId: string, rawRoles: unknown[], files: ProjectFile[]): RolesMigration {
  const roles = rawRoles.filter(isRole);
  const bound = legacyBindings(projectId);
  const hubs: HubBinding[] = [];
  const unassigned: UnassignedEntry[] = [];
  const fileBoards: Record<string, string> = {};
  for (const r of roles) {
    if (r.board && r.entry) fileBoards[r.entry] = r.board;
    const key = bound[r.id];
    const chipId = typeof key === "string" && key.startsWith("chip:") ? key.slice(5) : "";
    if (chipId && !hubs.some((h) => h.chipId === chipId)) hubs.push({ chipId, entry: r.entry });
    else unassigned.push({ name: r.role, entry: r.entry });
  }
  const entryOf = new Map(roles.map((r) => [r.id, r.entry]));
  const out = files.map((f) => {
    if (!f.name.toLowerCase().endsWith(REMOTE_EXT) || f.asset) return f;
    const content = migrateLayout(f.content, entryOf);
    return content === f.content ? f : { ...f, content };
  });
  return { hubs, unassigned, fileBoards, files: out };
}
