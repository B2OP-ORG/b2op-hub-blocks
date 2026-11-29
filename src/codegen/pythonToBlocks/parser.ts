// Tokenizer + recursive-descent parser for the Python subset the translator
// maps to blocks. It never throws: a statement it can't parse becomes a
// `Raw` statement covering its source lines (and its indented block), and
// expressions it doesn't model become `Opaque` nodes.

import type { Alias, Expr, Keyword, Module, Stmt } from "./ast";

type TokType = "NAME" | "NUMBER" | "STRING" | "OP" | "NEWLINE" | "INDENT" | "DEDENT" | "COMMENT" | "EOF" | "ERROR";

interface Tok {
  type: TokType;
  value: string;
  start: number;
  end: number;
  /** COMMENT only: alone on its line (not after code). */
  own?: boolean;
  /** STRING only: decoded value, or null for f-/byte strings (opaque). */
  str?: string | null;
  /** Indent column of the line the token starts (NEWLINE / INDENT). */
  col?: number;
}

const OPS3 = ["**=", "//=", ">>=", "<<=", "...", "!=="];
const OPS2 = ["**", "//", "==", "!=", "<=", ">=", "<<", ">>", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "@=", "->", ":="];
const OPS1 = "+-*/%@<>=()[]{},:.;&|^~!";

const KEYWORDS = new Set([
  "False", "None", "True", "and", "as", "assert", "async", "await", "break", "class", "continue", "def", "del",
  "elif", "else", "except", "finally", "for", "from", "global", "if", "import", "in", "is", "lambda", "nonlocal",
  "not", "or", "pass", "raise", "return", "try", "while", "with", "yield",
]);

function decodeString(body: string, raw: boolean): string {
  if (raw) return body;
  let out = "";
  for (let i = 0; i < body.length; i++) {
    const c = body[i];
    if (c !== "\\" || i + 1 >= body.length) { out += c; continue; }
    const e = body[++i];
    switch (e) {
      case "n": out += "\n"; break;
      case "t": out += "\t"; break;
      case "r": out += "\r"; break;
      case "0": out += "\0"; break;
      case "\\": out += "\\"; break;
      case "'": out += "'"; break;
      case '"': out += '"'; break;
      case "\n": break;
      case "x": out += String.fromCharCode(parseInt(body.slice(i + 1, i + 3), 16)); i += 2; break;
      case "u": out += String.fromCharCode(parseInt(body.slice(i + 1, i + 5), 16)); i += 4; break;
      default: out += "\\" + e;
    }
  }
  return out;
}

export function tokenize(src: string): Tok[] {
  const toks: Tok[] = [];
  const indents = [0];
  let i = 0;
  let depth = 0;
  let atLineStart = true;
  const n = src.length;
  while (i < n) {
    if (atLineStart && depth === 0) {
      // Measure indentation; blank / comment-only lines don't count.
      let col = 0;
      let j = i;
      while (j < n && (src[j] === " " || src[j] === "\t")) { col += src[j] === "\t" ? 8 - (col % 8) : 1; j++; }
      if (j >= n) { i = j; break; }
      if (src[j] === "\n" || src[j] === "\r") { i = j + 1; if (src[j] === "\r" && src[i] === "\n") i++; continue; }
      if (src[j] === "#") {
        let k = j;
        while (k < n && src[k] !== "\n") k++;
        toks.push({ type: "COMMENT", value: src.slice(j, k).replace(/\r$/, ""), start: j, end: k, own: true, col });
        i = k + 1;
        continue;
      }
      if (col > indents[indents.length - 1]) {
        indents.push(col);
        toks.push({ type: "INDENT", value: "", start: j, end: j, col });
      } else {
        while (col < indents[indents.length - 1]) {
          indents.pop();
          toks.push({ type: "DEDENT", value: "", start: j, end: j, col });
        }
        if (col !== indents[indents.length - 1]) toks.push({ type: "ERROR", value: "indent", start: j, end: j });
      }
      i = j;
      atLineStart = false;
    }
    const c = src[i];
    if (c === " " || c === "\t" || c === "\f") { i++; continue; }
    if (c === "\r" || c === "\n") {
      const start = i;
      i += c === "\r" && src[i + 1] === "\n" ? 2 : 1;
      if (depth === 0) {
        toks.push({ type: "NEWLINE", value: "", start, end: start });
        atLineStart = true;
      }
      continue;
    }
    if (c === "\\" && (src[i + 1] === "\n" || src[i + 1] === "\r")) {
      i += src[i + 1] === "\r" && src[i + 2] === "\n" ? 3 : 2;
      continue;
    }
    if (c === "#") {
      let k = i;
      while (k < n && src[k] !== "\n" && src[k] !== "\r") k++;
      toks.push({ type: "COMMENT", value: src.slice(i, k), start: i, end: k, own: false });
      i = k;
      continue;
    }
    // Strings (with optional prefix).
    const pm = /^([rRbBuUfF]{0,2})('''|"""|'|")/.exec(src.slice(i, i + 5));
    if (pm && (pm[1] === "" || /^(r|b|u|f|rb|br|fr|rf)$/i.test(pm[1]))) {
      const prefix = pm[1].toLowerCase();
      const q = pm[2];
      let j = i + pm[0].length;
      let closed = false;
      while (j < n) {
        if (src[j] === "\\") { j += 2; continue; }
        if (src.startsWith(q, j)) { closed = true; break; }
        if (q.length === 1 && (src[j] === "\n" || src[j] === "\r")) break;
        j++;
      }
      if (!closed) { toks.push({ type: "ERROR", value: "string", start: i, end: n }); return finish(toks, n, indents); }
      const body = src.slice(i + pm[0].length, j);
      const opaque = prefix.includes("f") || prefix.includes("b");
      toks.push({ type: "STRING", value: src.slice(i, j + q.length), start: i, end: j + q.length, str: opaque ? null : decodeString(body, prefix.includes("r")) });
      i = j + q.length;
      continue;
    }
    if (/[A-Za-z_\u0080-￿]/.test(c)) {
      let j = i + 1;
      while (j < n && /[A-Za-z0-9_\u0080-￿]/.test(src[j])) j++;
      toks.push({ type: "NAME", value: src.slice(i, j), start: i, end: j });
      i = j;
      continue;
    }
    if (/[0-9]/.test(c) || (c === "." && /[0-9]/.test(src[i + 1] ?? ""))) {
      const m = /^(?:0[xX][0-9a-fA-F_]+|0[bB][01_]+|0[oO][0-7_]+|(?:\d[\d_]*\.?[\d_]*|\.\d[\d_]*)(?:[eE][+-]?\d+)?[jJ]?)/.exec(src.slice(i));
      const len = m ? m[0].length : 1;
      toks.push({ type: "NUMBER", value: src.slice(i, i + len), start: i, end: i + len });
      i += len;
      continue;
    }
    const three = src.slice(i, i + 3);
    const two = src.slice(i, i + 2);
    let op: string | null = null;
    if (OPS3.includes(three)) op = three;
    else if (OPS2.includes(two)) op = two;
    else if (OPS1.includes(c)) op = c;
    if (!op) { toks.push({ type: "ERROR", value: c, start: i, end: i + 1 }); i++; continue; }
    if ("([{".includes(op)) depth++;
    else if (")]}".includes(op)) depth = Math.max(0, depth - 1);
    toks.push({ type: "OP", value: op, start: i, end: i + op.length });
    i += op.length;
  }
  return finish(toks, n, indents);
}

function finish(toks: Tok[], n: number, indents: number[]): Tok[] {
  const last = toks[toks.length - 1];
  if (last && last.type !== "NEWLINE" && last.type !== "DEDENT" && last.type !== "COMMENT") {
    toks.push({ type: "NEWLINE", value: "", start: n, end: n });
  }
  while (indents.length > 1) { indents.pop(); toks.push({ type: "DEDENT", value: "", start: n, end: n }); }
  toks.push({ type: "EOF", value: "", start: n, end: n });
  return toks;
}

class ParseError extends Error {}

const AUG_OPS = new Set(["+=", "-=", "*=", "/=", "//=", "%=", "**=", "&=", "|=", "^=", ">>=", "<<=", "@="]);
const COMPARE_OPS = new Set(["<", ">", "==", "!=", "<=", ">="]);
const BIN_PREC: [string[], number][] = [
  [["|"], 1], [["^"], 2], [["&"], 3], [["<<", ">>"], 4], [["+", "-"], 5], [["*", "/", "//", "%", "@"], 6],
];

class Parser {
  private toks: Tok[];
  private pos = 0;
  private src: string;
  /** Own-line comments waiting for the next statement. */
  private pending: { text: string; col: number }[] = [];
  /** A comment inside an expression was skipped (the statement can't be rebuilt without it). */
  private dropped = false;

  constructor(src: string) {
    this.src = src;
    // Comments go to `pending` / `trailing` as statements are parsed.
    this.toks = tokenize(src);
  }

  // --- token helpers -------------------------------------------------------

  private peek(o = 0): Tok {
    let p = this.pos;
    let k = o;
    for (;;) {
      const t = this.toks[p] ?? this.toks[this.toks.length - 1];
      if (t.type === "COMMENT") { p++; continue; }
      if (k === 0) return t;
      k--;
      p++;
    }
  }
  /** Consume the next significant token (comments are collected on the way). */
  private next(): Tok {
    this.skipComments();
    const t = this.toks[this.pos] ?? this.toks[this.toks.length - 1];
    if (t.type !== "EOF") this.pos++;
    return t;
  }
  private skipComments(): void {
    while (this.toks[this.pos]?.type === "COMMENT") {
      const t = this.toks[this.pos++];
      if (t.own) this.pending.push({ text: commentText(t.value), col: t.col ?? 0 });
      else this.dropped = true;
    }
  }
  private takePending(): string[] {
    const out = this.pending.map((c) => c.text);
    this.pending = [];
    return out;
  }
  private isOp(v: string, o = 0): boolean {
    const t = this.peek(o);
    return t.type === "OP" && t.value === v;
  }
  private isKw(v: string, o = 0): boolean {
    const t = this.peek(o);
    return t.type === "NAME" && t.value === v;
  }
  private eatOp(v: string): boolean {
    if (this.isOp(v)) { this.next(); return true; }
    return false;
  }
  private eatKw(v: string): boolean {
    if (this.isKw(v)) { this.next(); return true; }
    return false;
  }
  private expectOp(v: string): Tok {
    if (!this.isOp(v)) throw new ParseError(`expected ${v}`);
    return this.next();
  }
  private expectKw(v: string): Tok {
    if (!this.isKw(v)) throw new ParseError(`expected ${v}`);
    return this.next();
  }
  private expectName(): Tok {
    const t = this.peek();
    if (t.type !== "NAME" || KEYWORDS.has(t.value)) throw new ParseError("expected name");
    return this.next();
  }
  private prevEnd(): number {
    for (let p = this.pos - 1; p >= 0; p--) {
      const t = this.toks[p];
      if (t.type !== "COMMENT" && t.type !== "NEWLINE" && t.type !== "INDENT" && t.type !== "DEDENT") return t.end;
    }
    return 0;
  }

  // --- module / blocks -----------------------------------------------------

  parseModule(): Module {
    const body = this.parseStatements(true);
    return { source: this.src, body };
  }

  /** Statements until DEDENT (or EOF at top level). */
  private parseStatements(top: boolean): Stmt[] {
    const out: Stmt[] = [];
    let blockIndent = -1;
    for (;;) {
      this.skipComments();
      const t = this.toks[this.pos];
      if (t.type === "EOF" || (!top && t.type === "DEDENT")) break;
      if (t.type === "NEWLINE") { this.pos++; continue; }
      if (t.type === "DEDENT" || t.type === "INDENT") {
        // Stray indentation: keep the indented lines verbatim.
        out.push(this.rawFrom(this.pos));
        continue;
      }
      const st = this.parseStatement();
      if (blockIndent < 0) blockIndent = st.indent;
      out.push(st);
    }
    // Trailing comments indented like this block stay in it; the rest wait
    // for the next statement outside.
    const keep = top ? this.pending : this.pending.filter((c) => c.col >= blockIndent && blockIndent >= 0);
    if (keep.length) {
      const at = this.toks[this.pos].start;
      out.push({ kind: "Comment", start: at, end: at, indent: Math.max(blockIndent, 0), comments: keep.map((c) => c.text) });
      this.pending = this.pending.filter((c) => !keep.includes(c));
    }
    return out;
  }

  private parseStatement(): Stmt {
    const startPos = this.pos;
    const comments = this.takePending();
    const first = this.toks[this.pos];
    const indent = this.lineIndent(first.start);
    const outerDropped = this.dropped;
    this.dropped = false;
    try {
      const s = this.parseStatementInner(first.start, indent, comments);
      if (!this.dropped) return s;
    } catch {
      // fall through
    } finally {
      this.dropped = outerDropped;
    }
    // Unparsable (or it holds a comment no block can carry): rewind and keep
    // the whole statement (with its block) verbatim.
    this.pending = [];
    const raw = this.rawFrom(startPos);
    raw.comments = comments;
    return raw;
  }

  private lineIndent(offset: number): number {
    const ls = this.src.lastIndexOf("\n", offset - 1) + 1;
    let col = 0;
    for (let k = ls; k < offset; k++) col += this.src[k] === "\t" ? 8 - (col % 8) : 1;
    return col;
  }

  /** Raw statement from token `p`: to the end of its logical line plus any indented block. */
  private rawFrom(p: number): Stmt {
    this.pos = p;
    const startTok = this.toks[p];
    const indent = this.lineIndent(startTok.start);
    let level = 0;
    let end = startTok.end;
    const blockCols: number[] = [];
    // Comment lines left of the block they sit in, at its end, belong to
    // what follows (they are handed on as pending comments).
    let tail: Tok[] = [];
    const flush = () => {
      for (const c of tail) end = Math.max(end, c.end);
      tail = [];
    };
    for (;;) {
      const t = this.toks[this.pos];
      if (t.type === "EOF") break;
      if (t.type === "INDENT") { level++; blockCols.push(t.col ?? 0); this.pos++; continue; }
      if (t.type === "DEDENT") {
        if (level === 0) break;
        level--; blockCols.pop(); this.pos++;
        if (level === 0 && this.toks[this.pos]?.type !== "INDENT") break;
        continue;
      }
      this.pos++;
      if (t.type === "NEWLINE") {
        if (level === 0) {
          // An indented block may follow after comment lines.
          let q = this.pos;
          while (this.toks[q]?.type === "COMMENT") q++;
          if (this.toks[q]?.type !== "INDENT") break;
          for (; this.pos < q; this.pos++) end = Math.max(end, this.toks[this.pos].end);
        }
        continue;
      }
      if (t.type === "COMMENT" && t.own && level > 0 && (t.col ?? 0) < blockCols[blockCols.length - 1]) {
        tail.push(t);
        continue;
      }
      flush();
      end = Math.max(end, t.end);
    }
    for (const c of tail) this.pending.push({ text: commentText(c.value), col: c.col ?? 0 });
    // `break` / `continue` in it that may leave an enclosing loop (not
    // nested in a loop of its own): a rough check, erring on "yes".
    const text = this.src.slice(startTok.start, end);
    const exits = /\b(break|continue)\b/.test(text) && !/^\s*(for|while|def|class)\b/.test(text);
    return { kind: "Raw", start: startTok.start, end, indent, comments: [], exits };
  }

  /** Trailing comment on the current line (before its NEWLINE), if any. */
  private takeTrailing(): string | undefined {
    const t = this.toks[this.pos];
    if (t?.type === "COMMENT" && !t.own) { this.pos++; return commentText(t.value); }
    return undefined;
  }

  private endSimple(): string | undefined {
    if (this.isOp(";")) throw new ParseError("multiple statements on one line");
    const trailing = this.takeTrailing();
    const t = this.toks[this.pos];
    if (t.type === "NEWLINE") { this.pos++; return trailing; }
    if (t.type === "EOF" || t.type === "DEDENT") return trailing;
    throw new ParseError("expected end of line");
  }

  /** `:` + NEWLINE INDENT statements DEDENT (single-line bodies are not supported). */
  private parseBlock(): { body: Stmt[]; trailing?: string } {
    this.expectOp(":");
    const trailing = this.takeTrailing();
    if (this.toks[this.pos].type !== "NEWLINE") throw new ParseError("one-line block");
    this.pos++;
    this.skipCommentsInto();
    if (this.toks[this.pos].type !== "INDENT") throw new ParseError("expected indent");
    this.pos++;
    const body = this.parseStatements(false);
    if (this.toks[this.pos].type === "DEDENT") this.pos++;
    return { body, trailing };
  }

  private parseStatementInner(start: number, indent: number, comments: string[]): Stmt {
    const base = { start, indent, comments };
    const t = this.peek();
    if (t.type === "OP" && t.value === "@") {
      const decorators: Expr[] = [];
      while (this.eatOp("@")) {
        decorators.push(this.parseExpr());
        this.endSimple();
      }
      const fn = this.parseStatementInner(this.peek().start, indent, []);
      if (fn.kind !== "FunctionDef") throw new ParseError("decorated non-function");
      return { ...fn, start, comments, decorators };
    }
    if (t.type === "NAME") {
      switch (t.value) {
        case "if": return this.parseIf(base, false);
        case "while": {
          this.next();
          const test = this.parseNamedExpr();
          const { body, trailing } = this.parseBlock();
          const orelse = this.parseElse();
          return { kind: "While", test, body, orelse, ...base, end: this.prevEnd(), trailing };
        }
        case "for": {
          this.next();
          const target = this.parseTargetList();
          this.expectKw("in");
          const iter = this.parseExprList();
          const { body, trailing } = this.parseBlock();
          const orelse = this.parseElse();
          return { kind: "For", target, iter, body, orelse, ...base, end: this.prevEnd(), trailing };
        }
        case "def": {
          this.next();
          const name = this.expectName().value;
          this.expectOp("(");
          const params: string[] = [];
          while (!this.isOp(")")) {
            params.push(this.expectName().value);
            if (this.isOp("=") || this.isOp(":")) throw new ParseError("param default / annotation");
            if (!this.eatOp(",")) break;
          }
          this.expectOp(")");
          if (this.isOp("->")) throw new ParseError("return annotation");
          const { body, trailing } = this.parseBlock();
          return { kind: "FunctionDef", name, params, body, decorators: [], ...base, end: this.prevEnd(), trailing };
        }
        case "return": {
          this.next();
          const value = this.atLineEnd() ? null : this.parseExprList();
          const end = this.prevEnd();
          return { kind: "Return", value, ...base, end, trailing: this.endSimple() };
        }
        case "pass": case "break": case "continue": {
          this.next();
          const end = this.prevEnd();
          const kind = t.value === "pass" ? "Pass" : t.value === "break" ? "Break" : "Continue";
          return { kind, ...base, end, trailing: this.endSimple() };
        }
        case "global": {
          this.next();
          const names = [this.expectName().value];
          while (this.eatOp(",")) names.push(this.expectName().value);
          const end = this.prevEnd();
          return { kind: "Global", names, ...base, end, trailing: this.endSimple() };
        }
        case "import": {
          this.next();
          const names: Alias[] = [];
          do {
            let name = this.expectName().value;
            while (this.eatOp(".")) name += "." + this.expectName().value;
            const asname = this.eatKw("as") ? this.expectName().value : null;
            names.push({ name, asname });
          } while (this.eatOp(","));
          const end = this.prevEnd();
          return { kind: "Import", names, ...base, end, trailing: this.endSimple() };
        }
        case "from": {
          this.next();
          let module = "";
          while (this.isOp(".") || this.isOp("...")) module += this.next().value;
          if (!this.isKw("import")) {
            module += this.expectName().value;
            while (this.eatOp(".")) module += "." + this.expectName().value;
          }
          this.expectKw("import");
          const names: Alias[] = [];
          if (this.eatOp("*")) names.push({ name: "*", asname: null });
          else {
            const paren = this.eatOp("(");
            do {
              if (paren && this.isOp(")")) break;
              const name = this.expectName().value;
              const asname = this.eatKw("as") ? this.expectName().value : null;
              names.push({ name, asname });
            } while (this.eatOp(","));
            if (paren) this.expectOp(")");
          }
          const end = this.prevEnd();
          return { kind: "ImportFrom", module, names, ...base, end, trailing: this.endSimple() };
        }
        case "elif": case "else": case "except": case "finally":
        case "class": case "try": case "with": case "async": case "del": case "assert": case "raise":
        case "nonlocal": case "yield":
          throw new ParseError("unsupported statement");
      }
      if (t.value === "match" && this.peek(1).type !== "OP") throw new ParseError("match statement");
    }
    // Expression / assignment.
    const first = this.parseExprList(true);
    if (this.isOp("=")) {
      const targets = [first];
      let value: Expr = first;
      while (this.eatOp("=")) {
        value = this.parseExprList(true);
        targets.push(value);
      }
      targets.pop();
      const end = this.prevEnd();
      return { kind: "Assign", targets, value, ...base, end, trailing: this.endSimple() };
    }
    const op = this.peek();
    if (op.type === "OP" && AUG_OPS.has(op.value)) {
      this.next();
      const value = this.parseExprList();
      const end = this.prevEnd();
      return { kind: "AugAssign", target: first, op: op.value.slice(0, -1), value, ...base, end, trailing: this.endSimple() };
    }
    if (this.isOp(":")) throw new ParseError("annotation");
    const end = this.prevEnd();
    return { kind: "Expr", value: first, ...base, end, trailing: this.endSimple() };
  }

  private atLineEnd(): boolean {
    const t = this.toks[this.pos];
    return t.type === "NEWLINE" || t.type === "EOF" || t.type === "DEDENT" || (t.type === "COMMENT" && !t.own);
  }

  private parseIf(base: { start: number; indent: number; comments: string[] }, elif: boolean): Stmt {
    this.next(); // if / elif
    const test = this.parseNamedExpr();
    const { body, trailing } = this.parseBlock();
    let orelse: Stmt[] = [];
    this.skipCommentsInto();
    if (this.isKw("elif") && this.lineIndent(this.peek().start) === base.indent) {
      const start = this.peek().start;
      const comments = this.takePending();
      orelse = [this.parseIf({ start, indent: base.indent, comments }, true)];
    } else {
      orelse = this.parseElse(base.indent);
    }
    return { kind: "If", test, body, orelse, elif, ...base, end: this.prevEnd(), trailing };
  }

  /** Own-line comments before an `elif` / `else` clause go to the pending list. */
  private skipCommentsInto(): void {
    while (this.toks[this.pos]?.type === "COMMENT") {
      const t = this.toks[this.pos++];
      this.pending.push({ text: commentText(t.value), col: t.col ?? 0 });
    }
  }

  private parseElse(indent?: number): Stmt[] {
    this.skipCommentsInto();
    if (!this.isKw("else")) return [];
    if (indent !== undefined && this.lineIndent(this.peek().start) !== indent) return [];
    if (this.pending.length) throw new ParseError("comment before else");
    this.next();
    return this.parseBlock().body;
  }

  // --- expressions ---------------------------------------------------------

  /** Comma-separated expressions; a bare tuple when there is a comma. */
  private parseExprList(allowStar = false): Expr {
    const start = this.peek().start;
    const first = allowStar && this.isOp("*") ? this.parseStarred() : this.parseExpr();
    if (!this.isOp(",")) return first;
    const elts = [first];
    while (this.eatOp(",")) {
      if (this.atLineEnd() || this.isOp("=") || this.isOp(")")) break;
      elts.push(allowStar && this.isOp("*") ? this.parseStarred() : this.parseExpr());
    }
    return { kind: "Tuple", elts, start, end: this.prevEnd() };
  }

  private parseStarred(): Expr {
    const start = this.next().start;
    this.parseExpr();
    return { kind: "Opaque", start, end: this.prevEnd() };
  }

  private parseTargetList(): Expr {
    const start = this.peek().start;
    this.inForTarget = true;
    try {
      const first = this.parseOr();
      if (!this.isOp(",")) return first;
      const elts = [first];
      while (this.eatOp(",")) {
        if (this.isKw("in")) break;
        elts.push(this.parseOr());
      }
      return { kind: "Tuple", elts, start, end: this.prevEnd() };
    } finally {
      this.inForTarget = false;
    }
  }

  /** `x := y` is kept opaque. */
  private parseNamedExpr(): Expr {
    const start = this.peek().start;
    const e = this.parseExpr();
    if (this.eatOp(":=")) {
      this.parseExpr();
      return { kind: "Opaque", start, end: this.prevEnd() };
    }
    return e;
  }

  parseExpr(): Expr {
    const start = this.peek().start;
    if (this.isKw("lambda")) {
      this.next();
      while (!this.isOp(":")) {
        if (this.atLineEnd()) throw new ParseError("bad lambda");
        this.next();
      }
      this.next();
      this.parseExpr();
      return { kind: "Opaque", start, end: this.prevEnd() };
    }
    const body = this.parseOr();
    if (this.isKw("if") && !this.atLineEnd()) {
      this.next();
      const test = this.parseOr();
      this.expectKw("else");
      const orelse = this.parseExpr();
      return { kind: "IfExp", test, body, orelse, start, end: this.prevEnd() };
    }
    return body;
  }

  private parseOr(): Expr {
    let left = this.parseAnd();
    while (this.isKw("or")) {
      this.next();
      const right = this.parseAnd();
      left = { kind: "BoolOp", op: "or", left, right, start: left.start, end: right.end };
    }
    return left;
  }

  private parseAnd(): Expr {
    let left = this.parseNot();
    while (this.isKw("and")) {
      this.next();
      const right = this.parseNot();
      left = { kind: "BoolOp", op: "and", left, right, start: left.start, end: right.end };
    }
    return left;
  }

  private parseNot(): Expr {
    if (this.isKw("not")) {
      const start = this.next().start;
      const operand = this.parseNot();
      return { kind: "UnaryOp", op: "not", operand, start, end: operand.end };
    }
    return this.parseCompare();
  }

  private compareOp(): string | null {
    const t = this.peek();
    if (t.type === "OP" && COMPARE_OPS.has(t.value)) { this.next(); return t.value; }
    if (this.isKw("in")) { this.next(); return "in"; }
    if (this.isKw("not") && this.isKw("in", 1)) { this.next(); this.next(); return "not in"; }
    if (this.isKw("is")) {
      this.next();
      if (this.eatKw("not")) return "is not";
      return "is";
    }
    return null;
  }

  private parseCompare(): Expr {
    const left = this.parseBin(1);
    const ops: string[] = [];
    const rights: Expr[] = [];
    for (;;) {
      const save = this.pos;
      const op = this.compareOp();
      if (!op) break;
      if (op === "in" && this.inForTarget) { this.pos = save; break; }
      ops.push(op);
      rights.push(this.parseBin(1));
    }
    if (!ops.length) return left;
    return { kind: "Compare", left, ops, rights, start: left.start, end: rights[rights.length - 1].end };
  }
  private inForTarget = false;

  private parseBin(level: number): Expr {
    if (level > BIN_PREC.length) return this.parseUnary();
    const [ops] = BIN_PREC[level - 1];
    let left = this.parseBin(level + 1);
    for (;;) {
      const t = this.peek();
      if (t.type !== "OP" || !ops.includes(t.value)) break;
      this.next();
      const right = this.parseBin(level + 1);
      left = { kind: "BinOp", op: t.value, left, right, start: left.start, end: right.end };
    }
    return left;
  }

  private parseUnary(): Expr {
    const t = this.peek();
    if (t.type === "OP" && (t.value === "-" || t.value === "+" || t.value === "~")) {
      this.next();
      const operand = this.parseUnary();
      return { kind: "UnaryOp", op: t.value, operand, start: t.start, end: operand.end };
    }
    return this.parsePower();
  }

  private parsePower(): Expr {
    const start = this.peek().start;
    if (this.isKw("await")) {
      this.next();
      this.parsePower();
      return { kind: "Opaque", start, end: this.prevEnd() };
    }
    const base = this.parsePostfix(this.parseAtom());
    if (this.isOp("**")) {
      this.next();
      const exp = this.parseUnary();
      return { kind: "BinOp", op: "**", left: base, right: exp, start: base.start, end: exp.end };
    }
    return base;
  }

  private parsePostfix(e: Expr): Expr {
    for (;;) {
      if (this.isOp(".")) {
        this.next();
        const attr = this.peek();
        if (attr.type !== "NAME") throw new ParseError("expected attribute");
        this.next();
        e = { kind: "Attribute", value: e, attr: attr.value, start: e.start, end: attr.end };
      } else if (this.isOp("(")) {
        this.next();
        const args: Expr[] = [];
        const keywords: Keyword[] = [];
        let opaque = false;
        while (!this.isOp(")")) {
          if (this.isOp("*") || this.isOp("**")) {
            this.next();
            this.parseExpr();
            opaque = true;
          } else if (this.peek().type === "NAME" && this.isOp("=", 1)) {
            const arg = this.next().value;
            this.next();
            keywords.push({ arg, value: this.parseExpr() });
          } else {
            const a = this.parseNamedExpr();
            if (this.isKw("for")) { this.skipComprehension(")"); opaque = true; break; }
            args.push(a);
          }
          if (!this.eatOp(",")) break;
        }
        const close = this.expectOp(")");
        e = opaque
          ? { kind: "Opaque", start: e.start, end: close.end }
          : { kind: "Call", func: e, args, keywords, start: e.start, end: close.end };
      } else if (this.isOp("[")) {
        this.next();
        const index = this.parseSubscript();
        const close = this.expectOp("]");
        e = { kind: "Subscript", value: e, index, start: e.start, end: close.end };
      } else return e;
    }
  }

  private parseSubscript(): Expr {
    const start = this.peek().start;
    const part = (): Expr | null => (this.isOp(":") || this.isOp("]") || this.isOp(",") ? null : this.parseExpr());
    const lower = part();
    if (!this.isOp(":")) {
      if (this.isOp(",")) {
        const elts = [lower!];
        while (this.eatOp(",")) { if (this.isOp("]")) break; elts.push(this.parseExpr()); }
        return { kind: "Tuple", elts, start, end: this.prevEnd() };
      }
      if (!lower) throw new ParseError("empty subscript");
      return lower;
    }
    this.next();
    const upper = part();
    let step: Expr | null = null;
    if (this.eatOp(":")) step = part();
    return { kind: "Slice", lower, upper, step, start, end: this.prevEnd() };
  }

  /** Skip `for ... in ... [if ...]` up to (not including) the closing bracket. */
  private skipComprehension(close: string): void {
    let depth = 0;
    for (;;) {
      const t = this.peek();
      if (t.type === "EOF" || t.type === "NEWLINE") throw new ParseError("unterminated comprehension");
      if (t.type === "OP") {
        if ("([{".includes(t.value)) depth++;
        else if (")]}".includes(t.value)) {
          if (depth === 0) {
            if (t.value !== close) throw new ParseError("bracket mismatch");
            return;
          }
          depth--;
        }
      }
      this.next();
    }
  }

  private parseAtom(): Expr {
    const t = this.peek();
    if (t.type === "NUMBER") {
      this.next();
      const clean = t.value.replace(/_/g, "");
      if (/[jJ]$/.test(clean)) return { kind: "Opaque", start: t.start, end: t.end };
      let value: number;
      if (/^0[xX]/.test(clean)) value = parseInt(clean.slice(2), 16);
      else if (/^0[bB]/.test(clean)) value = parseInt(clean.slice(2), 2);
      else if (/^0[oO]/.test(clean)) value = parseInt(clean.slice(2), 8);
      else value = Number(clean);
      return { kind: "Num", raw: t.value, value, start: t.start, end: t.end };
    }
    if (t.type === "STRING") {
      // Adjacent literals concatenate.
      let value: string | null = "";
      let end = t.end;
      while (this.peek().type === "STRING") {
        const s = this.next();
        value = value === null || s.str === null || s.str === undefined ? null : value + s.str;
        end = s.end;
      }
      if (value === null || end !== t.end) return value === null ? { kind: "Opaque", start: t.start, end } : { kind: "Opaque", start: t.start, end };
      return { kind: "Str", value, start: t.start, end };
    }
    if (t.type === "NAME") {
      if (t.value === "True" || t.value === "False" || t.value === "None") {
        this.next();
        return { kind: "Const", value: t.value, start: t.start, end: t.end };
      }
      if (KEYWORDS.has(t.value)) throw new ParseError(`unexpected ${t.value}`);
      this.next();
      return { kind: "Name", id: t.value, start: t.start, end: t.end };
    }
    if (t.type === "OP") {
      if (t.value === "(") {
        this.next();
        if (this.isOp(")")) {
          const close = this.next();
          return { kind: "Tuple", elts: [], start: t.start, end: close.end };
        }
        const first = this.isOp("*") ? this.parseStarred() : this.parseNamedExpr();
        if (this.isKw("for")) {
          this.skipComprehension(")");
          const close = this.expectOp(")");
          return { kind: "Opaque", start: t.start, end: close.end };
        }
        if (this.isOp(",")) {
          const elts = [first];
          while (this.eatOp(",")) { if (this.isOp(")")) break; elts.push(this.isOp("*") ? this.parseStarred() : this.parseExpr()); }
          const close = this.expectOp(")");
          return { kind: "Tuple", elts, start: t.start, end: close.end };
        }
        const close = this.expectOp(")");
        // Parentheses only group: keep the inner node, widened to the parens.
        return { ...first, start: t.start, end: close.end };
      }
      if (t.value === "[") {
        this.next();
        const elts: Expr[] = [];
        while (!this.isOp("]")) {
          const e = this.isOp("*") ? this.parseStarred() : this.parseNamedExpr();
          if (this.isKw("for")) {
            this.skipComprehension("]");
            const close = this.expectOp("]");
            return { kind: "Opaque", start: t.start, end: close.end };
          }
          elts.push(e);
          if (!this.eatOp(",")) break;
        }
        const close = this.expectOp("]");
        return { kind: "List", elts, start: t.start, end: close.end };
      }
      if (t.value === "{") {
        this.next();
        const keys: Expr[] = [];
        const values: Expr[] = [];
        let opaque = false;
        while (!this.isOp("}")) {
          if (this.isOp("**")) { this.next(); this.parseExpr(); opaque = true; }
          else {
            const k = this.parseExpr();
            if (this.isKw("for")) { this.skipComprehension("}"); opaque = true; break; }
            if (this.eatOp(":")) {
              const v = this.parseExpr();
              if (this.isKw("for")) { this.skipComprehension("}"); opaque = true; break; }
              keys.push(k);
              values.push(v);
            } else opaque = true; // set literal
          }
          if (!this.eatOp(",")) break;
        }
        const close = this.expectOp("}");
        if (opaque) return { kind: "Opaque", start: t.start, end: close.end };
        return { kind: "Dict", keys, values, start: t.start, end: close.end };
      }
      if (t.value === "...") {
        this.next();
        return { kind: "Opaque", start: t.start, end: t.end };
      }
    }
    throw new ParseError(`unexpected ${t.value || t.type}`);
  }
}

function commentText(raw: string): string {
  return raw.replace(/^#\s?/, "").replace(/\s+$/, "");
}

/** Parse Python source. Never throws. */
export function parsePython(source: string): Module {
  return new Parser(source.replace(/\r\n?/g, "\n")).parseModule();
}

/** Parse one expression; null if it isn't exactly one well-formed expression. */
export function parseExpression(source: string): Expr | null {
  const m = parsePython(source);
  if (m.body.length !== 1) return null;
  const s = m.body[0];
  return s.kind === "Expr" ? s.value : null;
}
