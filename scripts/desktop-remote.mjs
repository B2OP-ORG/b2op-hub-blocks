// Golden files for the desktop app's remote controller layouts (desktop/src/remote): `.remote`
// files as the web app reads them (src/remote/layout.ts parseLayout) and writes them back
// (serializeLayout), the remote names they define and the conflicts between them. The C++ port
// must give the same bytes. Used by export-desktop.mjs.
//
// desktop/tests/data/golden/remote.json:
//   cases:    [{ name, content, layout, symbols, conflicts }]
//               layout     serializeLayout(parseLayout(content)), or null when it does not read
//               symbols    [role, name, id, type, kind] of layoutSymbols()
//               conflicts  { names: [...], ids: [...] } of symbolConflicts()
//   made:     [{ name, kinds, layout }]  widgets made one after another (uids "u0", "u1", …)
//   names:    [{ name, kind, problem }]  nameProblem() in English, or null
//   previews: [{ widget, value }]        previewIndicatorValue()
//   applies:  [{ files, entry, applies }]

export const remoteGoldenExporters = [
  { file: "remote.json", data: async (load) => collectRemote(load) },
];

/** xorshift32 with a fixed seed. */
function rng(seed) {
  let s = seed >>> 0 || 1;
  const next = () => {
    s ^= s << 13; s >>>= 0;
    s ^= s >>> 17;
    s ^= s << 5; s >>>= 0;
    return s / 0x100000000;
  };
  return { next, int: (n) => Math.floor(next() * n), pick: (xs) => xs[Math.floor(next() * xs.length)], chance: (p) => next() < p };
}

/** Values every optional property is tried with. */
const PROPS = {
  angle: [0, 30, 90, 359, 12.5],
  valueType: ["int", "float", "bool", "str", "nope"],
  min: [-100, 0, 2.5, -1000000],
  max: [100, 255, 1e21, 0.1],
  step: [1, 0.5, 0],
  initial: [0, 50, -3.25],
  springBack: [true, false],
  style: ["bar", "dial"],
  color: ["#22c55e", "#ff0000", "red"],
  idY: [1, 7, 200],
  x: [0, -16, 96, 3.5],
  y: [0, -8, 400],
  w: [8, 240, 333],
  h: [8, 64, 1.5],
  extra: [{ nested: [1, "two", null] }, "kept", 1e-7],
};

async function collectRemote(load) {
  const i18next = (await import("i18next")).default;
  await load("/src/i18n/index.ts");
  await i18next.changeLanguage("en");
  const layout = await load("/src/remote/layout.ts");
  const kinds = Object.keys(layout.KIND_LABEL);
  const file = layout.DEFAULT_REMOTE_FILE;

  const cases = [];
  const add = (name, content) => {
    let out = null;
    let symbols = [];
    let conflicts = { names: [], ids: [] };
    try {
      const parsed = layout.parseLayout(content);
      // Widgets without a uid get a random one: "<new>" in the golden file.
      const raw = content.trim() ? JSON.parse(content).widgets : [];
      const kept = raw.filter((w) => !!w && typeof w === "object" && typeof w.kind === "string" && w.kind in layout.KIND_LABEL && typeof w.name === "string");
      kept.forEach((w, i) => { if (!(typeof w.uid === "string" && w.uid)) parsed.widgets[i].uid = "<new>"; });
      out = layout.serializeLayout(parsed);
      const syms = layout.layoutSymbols(parsed, file);
      symbols = syms.map((s) => [s.role, s.name, s.id, s.type, s.kind]);
      const c = layout.symbolConflicts(syms);
      conflicts = { names: [...c.names].sort(), ids: [...c.ids].sort((a, b) => a - b) };
    } catch {
      // A file that does not read: only that is compared.
    }
    cases.push({ name, content, layout: out, symbols, conflicts });
  };
  const doc = (widgets, extra = {}) => JSON.stringify({ format: "b2op-remote", version: 1, widgets, ...extra }, null, 2) + "\n";

  // Widgets made one after another: names, ids, sizes, defaults.
  const made = [];
  const make = (name, list) => {
    const l = layout.emptyLayout();
    list.forEach((kind, i) => {
      const w = layout.makeWidget(kind, 8 * i + 3, 5 * i - 4, layout.layoutSymbols(l, file));
      w.uid = `u${i}`;
      l.widgets.push(w);
    });
    made.push({ name, kinds: list, layout: layout.serializeLayout(l) });
    return l;
  };
  for (const kind of kinds) make(`kind ${kind}`, [kind]);
  make("every kind", kinds);
  make("several of a kind", ["slider", "slider", "slider", "joystick", "joystick", "led", "led", "button"]);
  const all = make("all again", [...kinds, ...kinds]);

  // Files: the made layouts as the web app writes them, read again.
  for (const m of made) add(`made ${m.name}`, m.layout);
  // Widgets as an older version or another tool wrote them: keys in their order, gaps, extras.
  add("empty content", "");
  add("only spaces", "  \n");
  add("empty layout", doc([]));
  add("missing defaults", doc([{ kind: "slider", name: "s", id: 3, x: 0, y: 0 }, { kind: "gauge", name: "g", id: 4, x: 8, y: 8, style: "dial" }]));
  add("keys in another order", doc([{ uid: "a", kind: "button", name: "go", id: 1, x: 16, y: 24, w: 128, h: 64 },
    { name: "speed", id: 0, kind: "slider", x: -8, y: 0, w: 240, h: 72, uid: "b", min: 0, max: 255, initial: 10, springBack: true }]));
  add("unknown widget properties", doc([{ uid: "a", kind: "led", name: "lamp", id: 2, x: 0, y: 0, w: 104, h: 72, glow: 3, future: { x: [1, 2] } }]));
  add("unknown layout properties", doc([], { title: "dropped", files: ["main.py", 7, "lib/a.py"] }));
  add("files", doc([], { files: ["main.py"] }));
  add("empty files", doc([], { files: [] }));
  add("bad widgets", doc([null, 5, "x", { kind: "nope", name: "a", id: 1 }, { kind: "slider", id: 2 }, { kind: "slider", name: 7 },
    { uid: "", kind: "switch", name: "ok", id: 9, x: 0, y: 0 }, { uid: "k", kind: "led", name: "kept", id: 3, x: 0, y: 0 }]));
  add("duplicates", doc([{ uid: "a", kind: "slider", name: "x", id: 1, x: 0, y: 0 }, { uid: "b", kind: "display", name: "x", id: 1, x: 0, y: 0 },
    { uid: "c", kind: "joystick", name: "j", id: 1, idY: 2, x: 0, y: 0 }, { uid: "d", kind: "led", name: "j_x", id: 5, x: 0, y: 0 }]));
  add("joystick without idY", doc([{ uid: "a", kind: "joystick", name: "j", id: 7, x: 0, y: 0 }]));
  add("numbers", doc([{ uid: "a", kind: "slider", name: "s", id: 1, x: 1.0, y: 2.50, w: 1e2, h: 72, min: -0.0, max: 1e21, step: 0.1, initial: 1e-7 }]));
  add("texts", doc([{ uid: "a", kind: "display", name: "Árvíz \"x\" \\ \n\t\u0001", id: 1, x: 0, y: 0 }]));
  add("compact JSON", JSON.stringify({ format: "b2op-remote", version: 1, widgets: [{ uid: "a", kind: "button", name: "b", id: 0, x: 0, y: 0, w: 128, h: 64 }] }));
  add("not json", "{");
  add("not a layout", JSON.stringify({ format: "b2op-scene", widgets: [] }));
  add("no widgets", JSON.stringify({ format: "b2op-remote", version: 1 }));
  add("newer", JSON.stringify({ format: "b2op-remote", version: 2, widgets: [] }));
  add("older", JSON.stringify({ format: "b2op-remote", version: 0, widgets: [] }));
  add("no version", JSON.stringify({ format: "b2op-remote", widgets: [] }));

  // Random layouts.
  const r = rng(20261223);
  const propNames = Object.keys(PROPS);
  for (let n = 0; n < 30; n++) {
    const widgets = [];
    for (let i = r.int(10); i >= 0; i--) {
      const w = { uid: `r${n}_${i}`, kind: r.pick(kinds), name: r.pick(["a", "speed", "x_y", "lamp", "j"]) + (r.chance(0.5) ? i : ""), id: r.int(12), x: 8 * r.int(30) - 40, y: 8 * r.int(20) };
      for (let k = r.int(6); k > 0; k--) {
        const prop = r.pick(propNames);
        w[prop] = r.pick(PROPS[prop]);
      }
      widgets.push(w);
    }
    add(`random ${n}`, doc(widgets, r.chance(0.3) ? { files: ["main.py"] } : {}));
  }

  const names = [];
  for (const kind of ["slider", "joystick", "display"])
    for (const name of ["speed", "", "2x", "_x", "x y", "get", "items", "while", "None", "a".repeat(30), "a".repeat(31), "a".repeat(32), "a".repeat(33), "Ünő", "ab_cd1"])
      names.push({ name, kind, problem: layout.nameProblem(name, kind) });

  const previews = [];
  for (const w of all.widgets)
    for (const valueType of [undefined, "int", "float", "bool", "str"])
      previews.push({ widget: { ...w, ...(valueType ? { valueType } : {}) }, value: layout.previewIndicatorValue({ ...w, ...(valueType ? { valueType } : {}) }) ?? null });

  const applies = [];
  for (const files of [undefined, [], ["a.py"], ["a.py", "b.py"]])
    for (const entry of [undefined, "a.py", "b.py"])
      applies.push({ files: files ?? null, entry: entry ?? null, applies: layout.layoutAppliesTo(files ? { files } : {}, entry) });

  return { cases, made, names, previews, applies };
}
