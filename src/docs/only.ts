// Guide sections for one of the two apps. The guides are shared by this web app and the
// desktop app (desktop/), and a few texts fit only one of them:
//
//   ::: only desktop
//   Text for the desktop app.
//   :::
//
// The same with `web`. Sections cannot contain each other; `::: api <name>` may stand in one.
// Use it sparingly: wording that fits both apps is better. The desktop app has the same
// function in desktop/src/docs/Pages.cpp.

export type GuideApp = "web" | "desktop";

const OPEN_RE = /^:::[ \t]*only[ \t]+(\S+)[ \t]*$/;
const CLOSE_RE = /^:::[ \t]*$/;

/** `md` without the marker lines and without the sections for the other app. */
export function onlyFor(md: string, app: GuideApp): string {
  const out: string[] = [];
  let section: string | null = null;
  for (const line of md.split("\n")) {
    const open = OPEN_RE.exec(line);
    if (open) section = open[1];
    else if (section !== null && CLOSE_RE.test(line)) section = null;
    else if (section === null || section === app) out.push(line);
  }
  return out.join("\n");
}

/** What is wrong with the sections of a guide, for the tests. */
export function onlyProblems(md: string): string[] {
  const problems: string[] = [];
  let section: { line: number } | null = null;
  for (const [i, line] of md.split("\n").entries()) {
    const at = `line ${i + 1}`;
    const open = OPEN_RE.exec(line);
    if (open) {
      if (section) problems.push(`${at}: a section inside the one of line ${section.line}`);
      if (open[1] !== "web" && open[1] !== "desktop") problems.push(`${at}: unknown app "${open[1]}"`);
      section = { line: i + 1 };
    } else if (CLOSE_RE.test(line)) {
      if (!section) problems.push(`${at}: ":::" without a section`);
      section = null;
    } else if (/^:::/.test(line) && !/^:::[ \t]*api[ \t]+[\w.]+[ \t]*$/.test(line)) problems.push(`${at}: unknown marker "${line}"`);
  }
  if (section) problems.push(`line ${section.line}: the section is not closed`);
  return problems;
}
