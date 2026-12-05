// Fails when user-visible English is written straight into UI code instead of
// the translation catalogs (src/i18n/locales/en). Put the text in a catalog and
// use t(); for text that must stay as written (code samples, dev-only menu
// items, product names) add `// i18n-ignore` on that line or the line above.

import { describe, expect, it } from "vitest";
import { readdirSync, readFileSync, statSync } from "node:fs";
import { join, relative } from "node:path";
import ts from "typescript";

const ROOT = join(__dirname, "..");
const SCAN = ["src/ui", "src/blocks", "src/App.tsx"];
/** Generated Python, not UI. */
const SKIP = [/^src\/blocks\/generators\//];

/** Attributes / properties whose string value is shown to the user. */
const TEXT_PROPS = new Set([
  "title", "label", "placeholder", "aria-label", "alt", "text", "hint", "detail", "body", "tooltip", "message0",
  "confirmLabel", "resetLabel", "resetTitle", "fitTitle", "emptyHint", "subtitle", "ariaLabel", "name",
]);
/** Calls whose string arguments are shown to the user. */
const TEXT_CALLS = new Set(["showAlert", "showConfirm", "showChoice", "showPrompt", "showList", "showPromptChoice", "notice", "setWarningText"]);

function files(path: string): string[] {
  const abs = join(ROOT, path);
  if (statSync(abs).isFile()) return [path];
  return readdirSync(abs).flatMap((f) => files(join(path, f)));
}

/** Looks like words for people rather than an identifier, value, path or CSS. */
function prose(s: string): boolean {
  const v = s.trim();
  if (!/[A-Za-z]{2,}/.test(v)) return false;
  if (/^(#|\.|var\(|rgba?\(|hsl|url\(|data:)|\d(px|em|%)|^[\w-]+:[\w-]/.test(v)) return false;
  return /[a-z]\s+[A-Za-z]/.test(v) || /^[A-Z][a-z]/.test(v) || /…$/.test(v);
}

interface Hit { file: string; line: number; text: string }

function scan(file: string): Hit[] {
  const src = readFileSync(join(ROOT, file), "utf8");
  const lines = src.split("\n");
  const sf = ts.createSourceFile(file, src, ts.ScriptTarget.Latest, true, file.endsWith(".tsx") ? ts.ScriptKind.TSX : ts.ScriptKind.TS);
  const hits: Hit[] = [];
  const add = (node: ts.Node, text: string) => {
    const line = sf.getLineAndCharacterOfPosition(node.getStart(sf)).line;
    if (/i18n-ignore/.test(lines[line]) || /i18n-ignore/.test(lines[line - 1] ?? "")) return;
    hits.push({ file, line: line + 1, text: text.trim().slice(0, 80) });
  };
  const literal = (n: ts.Node | undefined): string | null =>
    !n ? null
      : ts.isStringLiteral(n) || ts.isNoSubstitutionTemplateLiteral(n) ? n.text
      : ts.isTemplateExpression(n) ? [n.head.text, ...n.templateSpans.map((s) => s.literal.text)].join(" ")
      : ts.isJsxExpression(n) ? literal(n.expression)
      : null;
  const visit = (n: ts.Node) => {
    if (ts.isJsxText(n) && /[A-Za-z]{3,}/.test(n.text.replace(/&\w+;/g, ""))) add(n, n.text);
    else if (ts.isJsxAttribute(n) && TEXT_PROPS.has(n.name.getText(sf))) {
      const v = literal(n.initializer);
      if (v !== null && prose(v)) add(n, v);
    } else if (ts.isPropertyAssignment(n) && TEXT_PROPS.has(n.name.getText(sf).replace(/["']/g, ""))) {
      const v = literal(n.initializer);
      if (v !== null && prose(v)) add(n, v);
    } else if (ts.isCallExpression(n)) {
      const callee = n.expression.getText(sf).split(".").pop()!;
      if (TEXT_CALLS.has(callee)) for (const a of n.arguments) { const v = literal(a); if (v !== null && prose(v)) add(a, v); }
    } else if (ts.isNewExpression(n) && /Error$/.test(n.expression.getText(sf))) {
      const v = literal(n.arguments?.[0]);
      if (v !== null && prose(v)) add(n, v);
    }
    ts.forEachChild(n, visit);
  };
  visit(sf);
  return hits;
}

describe("UI text comes from the translation catalogs", () => {
  it("has no hard-coded English in src/ui, src/blocks and App.tsx", () => {
    const all = SCAN.flatMap(files)
      .map((f) => relative(ROOT, join(ROOT, f)).replace(/\\/g, "/"))
      .filter((f) => /\.tsx?$/.test(f) && !f.endsWith(".d.ts") && !SKIP.some((r) => r.test(f)));
    const hits = all.flatMap(scan).map((h) => `${h.file}:${h.line}: ${h.text}`);
    expect(hits, "Move these texts to src/i18n/locales/en (or mark them // i18n-ignore)").toEqual([]);
  });
});
