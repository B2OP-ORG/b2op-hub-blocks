// Guest session: projects live in memory only (nothing is written to this
// browser's storage and no folders are remembered). The flag lives in
// sessionStorage, so it ends when the tab closes; switching reloads the page.

const KEY = "b2op.guest";

export function isGuest(): boolean {
  try { return sessionStorage.getItem(KEY) === "1"; } catch { return false; }
}

export function setGuest(on: boolean): void {
  try {
    if (on) sessionStorage.setItem(KEY, "1");
    else sessionStorage.removeItem(KEY);
  } catch { /* storage blocked */ }
}
