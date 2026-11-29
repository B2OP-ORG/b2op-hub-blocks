// AST for the Python subset the Python → Blocks translator understands.
// Every node keeps its source span ([start, end) character offsets) so
// anything without a block equivalent can be kept verbatim.

export interface Span {
  start: number;
  end: number;
}

export type Expr =
  | ({ kind: "Name"; id: string } & Span)
  | ({ kind: "Num"; raw: string; value: number } & Span)
  | ({ kind: "Str"; value: string } & Span)
  | ({ kind: "Const"; value: "True" | "False" | "None" } & Span)
  | ({ kind: "BinOp"; op: string; left: Expr; right: Expr } & Span)
  | ({ kind: "UnaryOp"; op: string; operand: Expr } & Span)
  | ({ kind: "BoolOp"; op: "and" | "or"; left: Expr; right: Expr } & Span)
  | ({ kind: "Compare"; left: Expr; ops: string[]; rights: Expr[] } & Span)
  | ({ kind: "Call"; func: Expr; args: Expr[]; keywords: Keyword[] } & Span)
  | ({ kind: "Attribute"; value: Expr; attr: string } & Span)
  | ({ kind: "Subscript"; value: Expr; index: Expr } & Span)
  | ({ kind: "Slice"; lower: Expr | null; upper: Expr | null; step: Expr | null } & Span)
  | ({ kind: "List"; elts: Expr[] } & Span)
  | ({ kind: "Tuple"; elts: Expr[] } & Span)
  | ({ kind: "Dict"; keys: Expr[]; values: Expr[] } & Span)
  | ({ kind: "IfExp"; test: Expr; body: Expr; orelse: Expr } & Span)
  /** Valid Python the translator never maps (lambda, comprehension, f-string, …). */
  | ({ kind: "Opaque" } & Span);

export interface Keyword {
  arg: string;
  value: Expr;
}

export interface Alias {
  name: string;
  asname: string | null;
}

interface StmtBase extends Span {
  /** Indent column of the statement's first line. */
  indent: number;
  /** Comment lines directly above the statement (text after `# `). */
  comments: string[];
  /** Comment at the end of the statement's (first) line. */
  trailing?: string;
}

export type Stmt =
  | ({ kind: "Expr"; value: Expr } & StmtBase)
  | ({ kind: "Assign"; targets: Expr[]; value: Expr } & StmtBase)
  | ({ kind: "AugAssign"; target: Expr; op: string; value: Expr } & StmtBase)
  | ({ kind: "If"; test: Expr; body: Stmt[]; orelse: Stmt[]; elif: boolean } & StmtBase)
  | ({ kind: "While"; test: Expr; body: Stmt[]; orelse: Stmt[] } & StmtBase)
  | ({ kind: "For"; target: Expr; iter: Expr; body: Stmt[]; orelse: Stmt[] } & StmtBase)
  | ({ kind: "FunctionDef"; name: string; params: string[]; body: Stmt[]; decorators: Expr[] } & StmtBase)
  | ({ kind: "Return"; value: Expr | null } & StmtBase)
  | ({ kind: "Pass" } & StmtBase)
  | ({ kind: "Break" } & StmtBase)
  | ({ kind: "Continue" } & StmtBase)
  | ({ kind: "Global"; names: string[] } & StmtBase)
  | ({ kind: "Import"; names: Alias[] } & StmtBase)
  | ({ kind: "ImportFrom"; module: string; names: Alias[] } & StmtBase)
  /** Anything else (class, try, with, unparsable code, …): kept verbatim. */
  | ({ kind: "Raw"; exits?: boolean } & StmtBase)
  /** Comment lines with no statement after them in their block. */
  | ({ kind: "Comment" } & StmtBase);

export interface Module {
  source: string;
  body: Stmt[];
}

/** Source text of a statement, dedented to column 0 (whole lines). */
export function stmtText(source: string, s: Span & { indent: number }): string {
  const lineStart = source.lastIndexOf("\n", s.start - 1) + 1;
  let end = source.indexOf("\n", Math.max(s.end - 1, s.start));
  if (end < 0) end = source.length;
  return dedent(source.slice(lineStart, end), s.indent).replace(/\s+$/, "");
}

export function exprText(source: string, e: Span): string {
  return source.slice(e.start, e.end);
}

function dedent(text: string, n: number): string {
  if (n <= 0) return text;
  return text
    .split("\n")
    .map((l) => {
      let i = 0;
      while (i < n && i < l.length && (l[i] === " " || l[i] === "\t")) i++;
      return l.slice(i);
    })
    .join("\n");
}

const SKIP_KEYS = new Set(["start", "end", "indent", "comments", "trailing", "elif", "exits"]);

/**
 * Canonical structure of a node (no spans, comments or spelling: parentheses,
 * quotes and number formatting don't matter). Verbatim nodes (Raw, Opaque)
 * compare by their whitespace-collapsed text in `source`.
 */
export function dump(node: unknown, source: string): string {
  if (node === null || node === undefined) return "_";
  if (Array.isArray(node)) return `[${node.map((n) => dump(n, source)).join(",")}]`;
  if (typeof node !== "object") return JSON.stringify(node);
  const o = node as Record<string, unknown>;
  if (o.kind === "Raw" || o.kind === "Opaque") {
    const text = source.slice(o.start as number, o.end as number).replace(/\s+/g, " ").trim();
    return `{${o.kind}:${JSON.stringify(text)}}`;
  }
  const parts: string[] = [];
  for (const k of Object.keys(o).sort()) {
    if (SKIP_KEYS.has(k)) continue;
    if (k === "raw" && o.kind === "Num") continue;
    parts.push(`${k}:${dump(o[k], source)}`);
  }
  return `{${parts.join(",")}}`;
}

/** Copy of an expression parsed from a substring, with spans moved by `offset`. */
export function shiftSpans<T>(node: T, offset: number): T {
  if (Array.isArray(node)) return node.map((n) => shiftSpans(n, offset)) as T;
  if (!node || typeof node !== "object") return node;
  const out: Record<string, unknown> = {};
  for (const [k, v] of Object.entries(node as Record<string, unknown>)) {
    out[k] = (k === "start" || k === "end") && typeof v === "number" ? v + offset : shiftSpans(v, offset);
  }
  return out as T;
}
