// Names of the active project's hubs, for the "to hub" field of the message
// blocks. Kept here (not read from the store) because block fields and
// generators also run headless; the app syncs it (run/hubNames.ts).

let names: readonly string[] = [];

export function projectHubNames(): readonly string[] {
  return names;
}

export function setProjectHubNames(next: readonly string[]): void {
  names = [...new Set(next.filter(Boolean))].sort((a, b) => a.localeCompare(b));
}
