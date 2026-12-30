// Guide sections for one of the two apps. The guides are shared by this web app and the
// desktop app (desktop/), and a few texts fit only one of them:
//
//   ::: only desktop
//   Text for the desktop app.
//   :::
//
// The same with `web`. Sections cannot contain each other; `::: api <name>` may stand in one.
//
// A second kind of section gives the language server of the desktop app what a code block leaves
// out. It stands before the block and is never shown:
//
//   ::: setup
//   sensor: lpf2.devices.color_sensor
//   :::
//
// Use `only` sparingly: wording that fits both apps is better. The desktop app has the same
// function in desktop/src/docs/Pages.cpp.

export type GuideApp = "web" | "desktop";

const OPEN_RE = /^:::[ \t]*only[ \t]+(\S+)[ \t]*$/;
const SETUP_RE = /^:::[ \t]*setup[ \t]*$/;
const CLOSE_RE = /^:::[ \t]*$/;

/**
 * `md` without the marker lines and without the sections for the other app. Setup sections become
 * comments for the desktop app, which gives them to the code block that follows.
 */
export function onlyFor(md: string, app: GuideApp): string {
  const out: string[] = [];
  let section: string | null = null;
  for (const line of md.split("\n")) {
    const open = OPEN_RE.exec(line);
    if (open) section = open[1];
    else if (SETUP_RE.test(line)) {
      section = "setup";
      if (app === "desktop") out.push("<!-- setup");
    } else if (section !== null && CLOSE_RE.test(line)) {
      if (section === "setup" && app === "desktop") out.push("-->");
      section = null;
    } else if (section === "setup") {
      if (app === "desktop") out.push(line);
    }
    else if (section === null || section === app) out.push(line);
  }
  return out.join("\n");
}

/** What is wrong with the sections of a guide, for the tests. */
export function onlyProblems(md: string): string[] {
  const problems: string[] = [];
  let section: { line: number; setup: boolean } | null = null;
  const lines = md.split("\n");
  for (const [i, line] of lines.entries()) {
    const at = `line ${i + 1}`;
    const open = OPEN_RE.exec(line);
    if (open || SETUP_RE.test(line)) {
      if (section) problems.push(`${at}: a section inside the one of line ${section.line}`);
      if (open && open[1] !== "web" && open[1] !== "desktop") problems.push(`${at}: unknown app "${open[1]}"`);
      section = { line: i + 1, setup: !open };
    } else if (CLOSE_RE.test(line)) {
      if (!section) problems.push(`${at}: ":::" without a section`);
      else if (section.setup && lines[i + 1] !== "```python") problems.push(`${at}: a setup without Python code behind it`);
      section = null;
    } else if (/^:::/.test(line) && !/^:::[ \t]*api[ \t]+[\w.]+[ \t]*$/.test(line)) problems.push(`${at}: unknown marker "${line}"`);
  }
  if (section) problems.push(`line ${section.line}: the section is not closed`);
  return problems;
}
